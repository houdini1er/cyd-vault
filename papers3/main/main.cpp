// CYD Vault, version M5PaperS3 (ESP32-S3, encre electronique 960x540, tactile GT911)
// Aucun WiFi ni Bluetooth : le coffre reste hors ligne.
#include <algorithm>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#ifdef PAPER_SIM
#include "sim_platform.h"  // simulateur PC (captures d'ecran)
#else
#include <bootloader_random.h>
#include <driver/sdspi_host.h>
#include <driver/spi_master.h>
#include <esp_attr.h>
#include <esp_littlefs.h>
#include <esp_pm.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <sdmmc_cmd.h>
#include <M5Unified.h>
#include <esp_system.h>
#include "usb_keyboard.h"
#endif
#include "azerty_fr.h"
#include "timeutil.h"
#include "totp.h"
#include "vault2.h"

using std::max;
using std::min;
#define constrain(a, lo, hi) ((a) < (lo) ? (lo) : ((a) > (hi) ? (hi) : (a)))

static uint32_t msNow() { return (uint32_t)(esp_timer_get_time() / 1000); }
static void sleepMs(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

static const char* VAULT_PATH = "/lfs/vault2.bin";
static const char* TMP_PATH = "/lfs/vault2.tmp";
static const char* SD_PATH = "/sd/cydv2.bin";
static const char* SD_OLD = "/sd/cydv2.old";
static const char* SD_V1 = "/sd/cydvault.bin";  // sauvegarde de la version CYD
constexpr uint32_t AUTOLOCK_MS = 120000;         // verrouillage apres 2 min sans toucher
constexpr uint32_t POWEROFF_MS = 60000;          // extinction apres 1 min sur l'ecran verrouille
constexpr size_t MIN_MASTER = 10;
constexpr uint32_t OLD_DAYS = 365;               // mot de passe a changer apres un an

// Brochage de la carte SD du PaperS3 (bus SPI dedie)
constexpr int PIN_SD_SCK = 39, PIN_SD_MOSI = 38, PIN_SD_MISO = 40, PIN_SD_CS = 47;

static auto& lcd = M5.Display;
static nvs_handle_t prefs;
static sdmmc_card_t* sdCard = nullptr;

static Vault2 vault;
static Vault2 tmpVault;              // restauration et import
static VaultData v1Tmp;              // import d'un coffre CYD v1
EXT_RAM_BSS_ATTR static uint8_t fileBuf[V2_FILE_SIZE];  // donnees chiffrees uniquement
static uint8_t vKey[32];
static KdfParams vKdf;
static bool unlocked = false;

static bool soundOn = true;
static int32_t tzMin = 60;  // fuseau en minutes (France : UTC+1)
static bool euDst = true;   // heure d'ete europeenne automatique
static uint32_t lastTouch = 0;

// ---------------------------------------------------------------- Theme
constexpr uint32_t C_BLACK = 0x000000u;
constexpr uint32_t C_DARK = 0x444444u;
constexpr uint32_t C_MID = 0x777777u;
constexpr uint32_t C_GRAY = 0x999999u;
constexpr uint32_t C_LIGHT = 0xD8D8D8u;
constexpr uint32_t C_WHITE = 0xFFFFFFu;

constexpr int W = 960, H = 540, HDR = 56;

static const lgfx::IFont* F_SMALL = &fonts::FreeSans9pt7b;
static const lgfx::IFont* F_UI = &fonts::FreeSans12pt7b;
static const lgfx::IFont* F_UIB = &fonts::FreeSansBold12pt7b;
static const lgfx::IFont* F_BIG = &fonts::FreeSansBold18pt7b;
static const lgfx::IFont* F_HUGE = &fonts::FreeSansBold24pt7b;
static const lgfx::IFont* F_MONO = &fonts::FreeMonoBold18pt7b;  // 21 px par caractere
static const lgfx::IFont* F_CODE = &fonts::FreeMonoBold24pt7b;  // 28 px par caractere

enum Tone : uint8_t { T_GO, T_NAV, T_DANGER, T_ON, T_OFF };

// ---------------------------------------------------------------- Securite
static void wipe(void* p, size_t n) { mbedtls_platform_zeroize(p, n); }

static void forgetBtns();
static void flush();

// L'encre garde l'image sans courant : effacement complet, noir puis blanc
static void secureClear() {
  flush();
  lcd.waitDisplay();
  lcd.setEpdMode(epd_mode_t::epd_quality);
  lcd.fillScreen(C_BLACK);
  lcd.waitDisplay();
  lcd.fillScreen(C_WHITE);
  lcd.waitDisplay();
}

static void lockVault() {
  bool was = unlocked;
  forgetBtns();  // les libelles peuvent contenir des noms de sites
  wipe(&vault, sizeof(vault));
  wipe(vKey, sizeof(vKey));
  unlocked = false;
  if (was) secureClear();
}

// ---------------------------------------------------------------- Heure
static bool clockValid() { return time(nullptr) > 1735689600; }  // apres le 01/01/2025

static int64_t toLocal(int64_t utc) {
  return utc + tzMin * 60 + (euDst && euSummer(utc) ? 3600 : 0);
}

static void loadClock() {
  m5::rtc_datetime_t dt;
  if (!M5.Rtc.isEnabled() || !M5.Rtc.getDateTime(&dt) || !dt.date.isValid() || !dt.time.isValid())
    return;
  int64_t t = daysFromCivil(dt.date.year, dt.date.month, dt.date.date) * 86400 +
              dt.time.hours * 3600 + dt.time.minutes * 60 + dt.time.seconds;
  timeval tv = {(time_t)t, 0};
  settimeofday(&tv, nullptr);
}

static void saveClock(int64_t utc) {
  timeval tv = {(time_t)utc, 0};
  settimeofday(&tv, nullptr);
  int y, m, d;
  civilFromDays(utc / 86400, y, m, d);
  int s = (int)(utc % 86400);
  m5::rtc_datetime_t dt;
  dt.date = m5::rtc_date_t((int16_t)y, (int8_t)m, (int8_t)d, (int8_t)((utc / 86400 + 4) % 7));
  dt.time = m5::rtc_time_t((int8_t)(s / 3600), (int8_t)(s / 60 % 60), (int8_t)(s % 60));
  M5.Rtc.setDateTime(dt);
}

static uint32_t nowStamp() { return clockValid() ? (uint32_t)time(nullptr) : 0; }

// "12/03/2026"
static void formatDate(uint32_t utc, char* out, size_t n) {
  int y, m, d;
  civilFromDays(toLocal(utc) / 86400, y, m, d);
  snprintf(out, n, "%02d/%02d/%04d", d, m, y);
}

// Age lisible : "5 j", "3 mois", "2 ans"
static void formatAge(uint32_t since, char* out, size_t n) {
  out[0] = 0;
  if (!since || !clockValid()) return;
  int64_t days = ((int64_t)time(nullptr) - since) / 86400;
  if (days < 0) days = 0;
  if (days < 60) snprintf(out, n, "%d j", (int)days);
  else if (days < 730) snprintf(out, n, "%d mois", (int)(days / 30));
  else snprintf(out, n, "%d ans", (int)(days / 365));
}

// ---------------------------------------------------------------- Affichage
// Une mise a jour de l'encre par ecran : tout est dessine entre beginDraw et flush
static bool batching = false;
static int screenCount = 0;

static void beginDraw(epd_mode_t mode) {
  if (batching) return;
  lcd.setEpdMode(mode);
  lcd.startWrite();
  batching = true;
}

static void flush() {
  if (!batching) return;
  lcd.endWrite();
  batching = false;
}

static void text(const char* s, int x, int y, const lgfx::IFont* f, textdatum_t datum,
                 uint32_t fg = C_BLACK, uint32_t bg = C_WHITE) {
  lcd.setFont(f);
  lcd.setTextSize(1);
  lcd.setTextDatum(datum);
  lcd.setTextColor(fg, bg);
  lcd.drawString(s, x, y);
}

static int textW(const char* s, const lgfx::IFont* f) {
  lcd.setFont(f);
  lcd.setTextSize(1);
  return lcd.textWidth(s);
}

// Plus grande police dans laquelle le texte tient
static const lgfx::IFont* fit(const char* s, int w, const lgfx::IFont* big) {
  const lgfx::IFont* order[] = {F_HUGE, F_BIG, F_UIB, F_UI, F_SMALL};
  bool started = false;
  for (auto f : order) {
    if (f == big) started = true;
    if (started && textW(s, f) <= w) return f;
  }
  return F_SMALL;
}

static void centered(const char* s, int y, const lgfx::IFont* f = F_UI, uint32_t fg = C_BLACK) {
  text(s, W / 2, y, fit(s, W - 40, f), textdatum_t::middle_center, fg);
}

// Cadre a coins coupes (haut-gauche et bas-droite), epaisseur t
static void frame(int x, int y, int w, int h, uint32_t line, uint32_t fill, int t = 2) {
  int c = min(14, min(w, h) / 4);
  int x1 = x + w - 1, y1 = y + h - 1;
  lcd.fillRect(x, y, w, h, fill);
  lcd.fillTriangle(x, y, x + c, y, x, y + c, C_WHITE);
  lcd.fillTriangle(x1, y1, x1 - c, y1, x1, y1 - c, C_WHITE);
  for (int i = 0; i < t; i++) {
    int a = x + i, b = y + i, a1 = x1 - i, b1 = y1 - i, cc = c;
    lcd.drawLine(a + cc, b, a1, b, line);
    lcd.drawLine(a1, b, a1, b1 - cc, line);
    lcd.drawLine(a1, b1 - cc, a1 - cc, b1, line);
    lcd.drawLine(a1 - cc, b1, a, b1, line);
    lcd.drawLine(a, b1, a, b + cc, line);
    lcd.drawLine(a, b + cc, a + cc, b, line);
  }
}

// ---------------------------------------------------------------- Boutons
struct Btn {
  int x, y, w, h;
  bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

static void renderBtn(const Btn& b, const char* label, Tone t, bool menu, const char* tag,
                      const lgfx::IFont* font = nullptr) {
  uint32_t line = C_BLACK, fill = C_WHITE, fg = C_BLACK;
  int thick = 3;
  switch (t) {
    case T_GO: break;
    case T_NAV: line = C_DARK; thick = 2; break;
    case T_DANGER: fill = C_MID; fg = C_WHITE; break;
    case T_ON: fill = C_BLACK; fg = C_WHITE; break;
    case T_OFF: line = C_GRAY; fg = C_GRAY; thick = 2; break;
  }
  frame(b.x + 3, b.y + 3, b.w - 6, b.h - 6, line, fill, thick);
  int cy = b.y + b.h / 2;
  if (menu) {
    int tagW = tag && tag[0] ? textW(tag, F_UI) + 24 : 0;
    const lgfx::IFont* f = font ? font : fit(label, b.w - 40 - tagW, F_BIG);
    text(label, b.x + 22, cy, f, textdatum_t::middle_left, fg, fill);
    if (tagW)
      text(tag, b.x + b.w - 20, cy, F_UI, textdatum_t::middle_right, t == T_ON ? C_LIGHT : C_DARK,
           fill);
  } else {
    const lgfx::IFont* f = font ? font : fit(label, b.w - 16, b.h >= 70 ? F_BIG : F_UIB);
    text(label, b.x + b.w / 2, cy, f, textdatum_t::middle_center, fg, fill);
  }
}

// Libelles gardes pour pouvoir les effacer au verrouillage (noms de sites)
static int drawnCount = 0;
static void forgetBtns() { drawnCount = 0; }

static void drawBtn(const Btn& b, const char* label, Tone t = T_GO,
                    const lgfx::IFont* font = nullptr) {
  renderBtn(b, label, t, false, nullptr, font);
  drawnCount++;
}

static void menuBtn(const Btn& b, const char* label, Tone t = T_GO, const char* tag = nullptr,
                    const lgfx::IFont* font = nullptr) {
  char l[48];
  snprintf(l, sizeof(l), "> %s", label);
  renderBtn(b, l, t, true, tag, font);
  wipe(l, sizeof(l));
  drawnCount++;
}

// Tuile du menu principal : numero, libelle, ligne d'aide
static void tile(const Btn& b, const char* num, const char* label, const char* sub, Tone t) {
  uint32_t line = t == T_NAV ? C_DARK : C_BLACK, fill = t == T_DANGER ? C_MID : C_WHITE;
  uint32_t fg = t == T_DANGER ? C_WHITE : C_BLACK, dim = t == T_DANGER ? C_LIGHT : C_DARK;
  frame(b.x + 3, b.y + 3, b.w - 6, b.h - 6, line, fill, t == T_NAV ? 2 : 3);
  text(num, b.x + 24, b.y + 34, F_UIB, textdatum_t::middle_left, dim, fill);
  text(label, b.x + 24, b.y + b.h / 2 + 6, F_BIG, textdatum_t::middle_left, fg, fill);
  text(sub, b.x + 24, b.y + b.h - 38, F_UI, textdatum_t::middle_left, dim, fill);
  drawnCount++;
}

static void beep() {
  if (soundOn) M5.Speaker.tone(3200, 12);
}

// ---------------------------------------------------------------- Batterie
// La tension chute sous charge (encre, processeur) : on garde le maximum des mesures des
// 2 dernieres minutes, le plus proche de la tension au repos. 0 = pas de mesure plausible
static int batFilt = 0;
static int batNow = 0;  // derniere mediane, pour le diagnostic

static void sampleBattery(bool force = false) {
  static uint32_t last = 0;
  uint32_t now = msNow();
  if (!force && (now - last < 5000 || lcd.displayBusy())) return;
  last = now;
  int v[9], n = 0;
  for (int i = 0; i < 9; i++) {
    int mv = M5.Power.getBatteryVoltage();
    if (mv >= 2800 && mv <= 4500) v[n++] = mv;
  }
  if (n < 5) return;
  for (int i = 1; i < n; i++)  // tri par insertion (9 valeurs)
    for (int j = i; j > 0 && v[j - 1] > v[j]; j--) std::swap(v[j - 1], v[j]);
  static int hist[24];  // 24 mesures x 5 s = 2 min
  static int count = 0, pos = 0;
  batNow = v[n / 2];
  hist[pos] = batNow;
  pos = (pos + 1) % 24;
  if (count < 24) count++;
  int mx = 0;
  for (int i = 0; i < count; i++) mx = max(mx, hist[i]);
  batFilt = mx;
}

static int batteryMv() { return batFilt; }

// Courbe de decharge Li-ion (tension au repos -> %), arrondie a 5 %
static int batteryPercent(int mv) {
  static const int MV[] = {3300, 3600, 3700, 3750, 3800, 3870, 3950, 4050, 4150};
  static const int PC[] = {0, 5, 15, 25, 40, 55, 70, 85, 100};
  if (mv <= MV[0]) return 0;
  for (int i = 1; i < 9; i++)
    if (mv < MV[i]) {
      int p = PC[i - 1] + (mv - MV[i - 1]) * (PC[i] - PC[i - 1]) / (MV[i] - MV[i - 1]);
      return (p + 2) / 5 * 5;
    }
  return 100;
}

// ---------------------------------------------------------------- Bandeaux
static void batteryIcon(int x, int y, uint32_t fg, uint32_t bg) {
  int mv = batteryMv();
  bool chg = M5.Power.isCharging();
  // Sans chargeur, le pourcentage affiche ne remonte jamais
  static int shown = -1;
  static bool wasChg = false;
  int lvl = mv ? batteryPercent(mv) : 0;
  if (mv) {
    if (shown < 0 || chg || wasChg) shown = lvl;
    else shown = min(shown, lvl);
    lvl = shown;
  }
  wasChg = chg;
  lcd.drawRect(x, y, 40, 20, fg);
  lcd.drawRect(x + 1, y + 1, 38, 18, fg);
  lcd.fillRect(x + 40, y + 6, 4, 8, fg);
  lcd.fillRect(x + 4, y + 4, 32 * lvl / 100, 12, fg);
  char s[8];
  if (!mv) strlcpy(s, "--", sizeof(s));
  else snprintf(s, sizeof(s), chg ? "+%d%%" : "%d%%", lvl);
  text(s, x - 8, y + 10, F_UIB, textdatum_t::middle_right, fg, bg);
}

static void header(const char* t) {
  lcd.fillRect(0, 0, W, HDR, C_BLACK);
  text(t, 18, HDR / 2, fit(t, 560, F_BIG), textdatum_t::middle_left, C_WHITE, C_BLACK);
  batteryIcon(W - 64, HDR / 2 - 10, C_WHITE, C_BLACK);
  int x = W - 160;
  if (clockValid()) {
    int64_t l = toLocal(time(nullptr));
    char clk[8];
    snprintf(clk, sizeof(clk), "%02d:%02d", (int)(l % 86400 / 3600), (int)(l % 3600 / 60));
    text(clk, x, HDR / 2, F_UIB, textdatum_t::middle_right, C_WHITE, C_BLACK);
    x -= 90;
  }
  text(unlocked ? "OUVERT" : "VERROUILLE", x, HDR / 2, F_SMALL, textdatum_t::middle_right,
       C_LIGHT, C_BLACK);
  lcd.fillRect(0, HDR, W, 3, C_DARK);
}

static void title(const char* t) {
  forgetBtns();
  flush();
  // Rafraichissement complet regulier pour effacer les traces (ghosting)
  beginDraw(++screenCount % 12 == 0 ? epd_mode_t::epd_quality : epd_mode_t::epd_text);
  lcd.fillScreen(C_WHITE);
  header(t);
}

static void footer(const char* left, const char* right) {
  lcd.drawFastHLine(0, H - 34, W, C_GRAY);
  text(left, 16, H - 16, F_SMALL, textdatum_t::middle_left, C_DARK);
  text(right, W - 16, H - 16, F_SMALL, textdatum_t::middle_right, C_DARK);
}

static void padlock(int cx, int cy) {
  lcd.fillArc(cx, cy - 20, 34, 46, 180, 360, C_BLACK);
  lcd.fillRect(cx - 46, cy - 20, 12, 20, C_BLACK);
  lcd.fillRect(cx + 34, cy - 20, 12, 20, C_BLACK);
  frame(cx - 66, cy, 132, 96, C_BLACK, C_WHITE, 5);
  lcd.fillCircle(cx, cy + 38, 12, C_BLACK);
  lcd.fillRect(cx - 5, cy + 42, 10, 28, C_BLACK);
}

// Ecran d'attente pendant un calcul long (derivation de cle)
static void busy(const char* t) {
  title(t);
  frame(200, 190, 560, 140, C_BLACK, C_WHITE, 4);
  centered(t, 245, F_HUGE);
  centered("Argon2id : quelques secondes", 295, F_UI, C_DARK);
  flush();
}

static void splash() {
  forgetBtns();
  beginDraw(epd_mode_t::epd_quality);
  lcd.fillScreen(C_WHITE);
  padlock(W / 2, 150);
  lcd.setTextSize(2);
  lcd.setFont(F_BIG);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.setTextColor(C_BLACK, C_WHITE);
  lcd.drawString("CYD//VAULT", W / 2, 330);
  lcd.setTextSize(1);
  lcd.fillRect(300, 378, 360, 4, C_BLACK);
  centered("EDITION PAPER S3", 410, F_UIB, C_DARK);
  centered("INITIALISATION...", 450, F_UI, C_DARK);
  footer("AES-256-GCM + ARGON2ID", "HORS LIGNE");
  flush();
}

// Mot de passe en police a chasse fixe, par groupes de 4 (ou mot par mot pour une phrase).
// Chiffres soulignes, symboles sur fond gris (pas de couleur sur l'encre)
static void groupedPwd(const char* s, int x0, int y0, int maxW, bool phrase = false) {
  constexpr int CW = 21, LH = 46, GAP = 14;
  int perLine = 0;
  for (int w = 0; w + 4 * CW <= maxW; w += 4 * CW + GAP) perLine += 4;
  char ch[2] = {0, 0};
  lcd.setFont(F_MONO);
  lcd.setTextSize(1);
  lcd.setTextDatum(textdatum_t::top_left);
  int col = 0, row = 0;
  for (size_t i = 0; s[i]; i++) {
    int x, y;
    if (phrase) {  // un mot (separateur compris) ne se coupe jamais
      if (i == 0 || !isalnum((unsigned char)s[i - 1])) {
        size_t n = 0;
        while (s[i + n] && isalnum((unsigned char)s[i + n])) n++;
        if (s[i + n]) n++;
        if (col && (col + (int)n) * CW > maxW) { col = 0; row++; }
      }
      x = x0 + col * CW;
      y = y0 + row * LH;
      col++;
    } else {
      int c = (int)(i % perLine);
      x = x0 + c * CW + (c / 4) * GAP;
      y = y0 + (int)(i / perLine) * LH;
    }
    char c = s[i];
    bool digit = c >= '0' && c <= '9';
    bool alpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    uint32_t bg = C_WHITE;
    if (!digit && !alpha) {
      bg = C_LIGHT;
      lcd.fillRect(x, y - 2, CW, 34, bg);
    }
    ch[0] = c;
    lcd.setTextColor(C_BLACK, bg);
    lcd.drawString(ch, x, y);
    if (digit) lcd.fillRect(x + 2, y + 31, CW - 4, 3, C_BLACK);
  }
  wipe(ch, sizeof(ch));
}

// ---------------------------------------------------------------- Tactile
static void powerOffScreen();

// Attend un appui. 1 = appui, 0 = delai ecoule, -1 = verrouillage automatique
// Processeur a 80 MHz pendant l'attente d'un appui, 240 MHz le reste du temps
// (calculs, dessin, rafraichissement de l'encre)
static esp_pm_lock_handle_t cpuLock = nullptr;
static bool cpuFast = false;

static void cpuSpeed(bool fast) {
  if (!cpuLock || fast == cpuFast) return;
  if (fast) esp_pm_lock_acquire(cpuLock);
  else esp_pm_lock_release(cpuLock);
  cpuFast = fast;
}

static void initPower() {
  esp_pm_config_t pm = {};
  pm.max_freq_mhz = 240;
  pm.min_freq_mhz = 80;
  pm.light_sleep_enable = false;
  if (esp_pm_configure(&pm) == ESP_OK &&
      esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "ui", &cpuLock) == ESP_OK)
    cpuSpeed(true);
}

static int waitTapLoop(int& x, int& y, uint32_t timeoutMs);

// Correction du tactile par zones : 3 positions de reference par axe (gauche, centre, droite ;
// haut, milieu, bas), interpolation lineaire entre elles. Reglee par calibrateTouch()
constexpr int CAL_X[3] = {90, 480, 870}, CAL_Y[3] = {110, 300, 500};
struct TouchCal {
  float rx[3] = {90, 480, 870};   // position brute mesuree pour chaque CAL_X
  float ry[3] = {110, 300, 500};  // idem pour CAL_Y
};
static TouchCal tcal;

static float mapAxis(float raw, const float* r, const int* t) {
  int i = raw <= r[1] ? 0 : 1;  // segment haut/gauche ou bas/droite, prolonge aux bords
  return t[i] + (raw - r[i]) * (t[i + 1] - t[i]) / (r[i + 1] - r[i]);
}
static bool rawTouch = false;  // calibration en cours : coordonnees brutes
static bool waitIdle = false;  // calibration : n'ecouter qu'une fois l'encre rafraichie

static int waitTapFor(int& x, int& y, uint32_t timeoutMs) {
  int r = waitTapLoop(x, y, timeoutMs);
  cpuSpeed(true);
  return r;
}

static int waitTapLoop(int& x, int& y, uint32_t timeoutMs) {
  flush();
#ifdef PAPER_SIM
  if (simNextTap(x, y)) { lastTouch = msNow(); return 1; }
#endif
  // Le rafraichissement de l'encre perturbe le tactile capacitif
  if (waitIdle) lcd.waitDisplay();
  uint32_t start = msNow(), released = msNow();
  int32_t tx, ty;
  while (msNow() - released < 60) {  // relachement stable (anti-rebond)
    if (lcd.getTouch(&tx, &ty)) released = msNow();
    sleepMs(5);
  }
  for (;;) {
    if (lcd.getTouch(&tx, &ty)) {
      // Moyenne des positions pendant l'appui : le premier contact est souvent le bord du doigt
      int64_t sx = 0, sy = 0;
      int n = 0;
      int32_t px[40], py[40];
      bool busy[40];
      do {
        px[n] = tx;
        py[n] = ty;
        busy[n] = lcd.displayBusy();
        n++;
        sleepMs(10);
      } while (lcd.getTouch(&tx, &ty) && n < 40);
      if (n >= 2) {  // un effleurement isole est ignore (anti-rebond)
        // Le doigt qui se pose et qui se leve fausse la position : on ecarte les bords.
        // Points releves pendant un rafraichissement de l'encre ecartes s'il en reste d'autres
        int a = n >= 6 ? 2 : 0, b = n >= 6 ? n - 2 : n, cnt = 0;
        for (int pass = 0; pass < 2 && !cnt; pass++)
          for (int i = a; i < b; i++)
            if (pass || !busy[i]) {
              sx += px[i];
              sy += py[i];
              cnt++;
            }
        float fx = (float)sx / cnt, fy = (float)sy / cnt;
        if (!rawTouch) {
          fx = mapAxis(fx, tcal.rx, CAL_X);
          fy = mapAxis(fy, tcal.ry, CAL_Y);
        }
        x = constrain((int)lroundf(fx), 0, W - 1);
        y = constrain((int)lroundf(fy), 0, H - 1);
        lastTouch = msNow();
        beep();
        return 1;
      }
    }
    uint32_t now = msNow();
    if (unlocked && now - lastTouch > AUTOLOCK_MS) { lockVault(); return -1; }
    if (!unlocked && now - lastTouch > POWEROFF_MS) { powerOffScreen(); return -1; }
    sampleBattery();
    cpuSpeed(lcd.displayBusy());  // pleine vitesse tant que l'encre se rafraichit
    if (timeoutMs && now - start >= timeoutMs) return 0;
    sleepMs(10);
  }
}

static bool waitTap(int& x, int& y) {
  int r;
  while ((r = waitTapFor(x, y, 0)) == 0) {}
  return r > 0;
}

// ---------------------------------------------------------------- Boites
static void panel(const char* tagline, const char* msg, bool danger) {
  frame(90, 120, 780, 200, C_BLACK, C_WHITE, danger ? 5 : 3);
  int tw = textW(tagline, F_UIB) + 24;
  lcd.fillRect(120, 108, tw, 26, C_WHITE);
  text(tagline, 132, 121, F_UIB, textdatum_t::middle_left, danger ? C_BLACK : C_DARK);
  text(msg, W / 2, 222, fit(msg, 740, F_BIG), textdatum_t::middle_center);
}

static void message(const char* head, const char* msg) {
  title(head);
  panel("SYSTEME", msg, false);
  Btn ok{360, 370, 240, 90};
  drawBtn(ok, "OK", T_ON);
  int x, y;
  while (waitTap(x, y))
    if (ok.hit(x, y)) return;
}

static bool confirmBox(const char* head, const char* msg) {
  title(head);
  panel("CONFIRMATION", msg, true);
  Btn no{140, 370, 300, 90}, yes{520, 370, 300, 90};
  drawBtn(no, "NON", T_NAV);
  drawBtn(yes, "OUI", T_DANGER);
  int x, y;
  while (waitTap(x, y)) {
    if (no.hit(x, y)) return false;
    if (yes.hit(x, y)) return true;
  }
  return false;
}

// 1 = choix a, 2 = choix b, 0 = annulation
static int choiceBox(const char* head, const char* msg, const char* a, const char* b) {
  title(head);
  panel("CHOIX", msg, false);
  Btn ba{60, 370, 290, 90}, bb{370, 370, 290, 90}, back{680, 370, 220, 90};
  drawBtn(ba, a, T_ON);
  drawBtn(bb, b, T_GO);
  drawBtn(back, "ANNULER", T_NAV);
  int x, y;
  while (waitTap(x, y)) {
    if (ba.hit(x, y)) return 1;
    if (bb.hit(x, y)) return 2;
    if (back.hit(x, y)) return 0;
  }
  return 0;
}

// ---------------------------------------------------------------- Clavier
// AZERTY complet sur une page. false = annulation ou verrouillage
static bool keyboard(const char* head, char* out, size_t size, bool secret, size_t minLen) {
  static const char* LAYERS[3][4] = {
      {"1234567890-_", "azertyuiop@.", "qsdfghjklm!?", "wxcvbn,;:/+="},
      {"1234567890-_", "AZERTYUIOP@.", "QSDFGHJKLM!?", "WXCVBN,;:/+="},
      {"~`#$%^&*()[]", "{}<>\\|\"'", "", ""}};
  constexpr int KY = 146, KH = 76, KW = 80;
  const Btn cancel{0, 452, 130, 86}, shift{130, 452, 140, 86}, sym{270, 452, 130, 86},
      space{400, 452, 240, 86}, del{640, 452, 160, 86}, ok{800, 452, 160, 86};
  int layer = 0;
  size_t len = 0;
  wipe(out, size);

  auto field = [&](bool alone) {
    constexpr size_t SHOW = 42;
    char shown[SHOW + 1];
    size_t start = len > SHOW ? len - SHOW : 0;
    size_t n = len - start;
    for (size_t i = 0; i < n; i++)  // dernier caractere visible pour verifier la frappe
      shown[i] = (secret && start + i + 1 < len) ? '*' : out[start + i];
    shown[n] = 0;
    if (alone) beginDraw(epd_mode_t::epd_fastest);
    frame(8, 66, 944, 72, C_DARK, C_WHITE, 2);
    text(shown, 26, 102, F_MONO, textdatum_t::middle_left);
    if (n < SHOW) lcd.fillRect(26 + n * 21, 120, 19, 4, C_BLACK);  // curseur
    char cnt[12];
    snprintf(cnt, sizeof(cnt), "%u", (unsigned)len);
    text(cnt, 940, 80, F_SMALL, textdatum_t::middle_right, C_DARK);
    wipe(shown, sizeof(shown));
    if (alone) flush();
  };
  auto keys = [&](bool alone) {
    if (alone) beginDraw(epd_mode_t::epd_fast);
    lcd.fillRect(0, KY, W, H - KY, C_WHITE);
    for (int r = 0; r < 4; r++)
      for (int c = 0; c < (int)strlen(LAYERS[layer][r]); c++) {
        char k[2] = {LAYERS[layer][r][c], 0};
        renderBtn(Btn{c * KW, KY + r * KH, KW, KH}, k, T_GO, false, nullptr);
      }
    drawBtn(cancel, "ESC", T_DANGER);
    drawBtn(shift, "MAJ", layer == 1 ? T_ON : T_NAV);
    drawBtn(sym, "#+=", layer == 2 ? T_ON : T_NAV);
    drawBtn(space, "ESPACE", T_NAV);
    drawBtn(del, "<-", T_NAV);
    drawBtn(ok, "OK", T_ON);
    if (alone) flush();
  };
  auto banner = [&](const char* t) {
    beginDraw(epd_mode_t::epd_fast);
    header(t);
    flush();
  };

  title(head);
  field(false);
  keys(false);
  bool warned = false;
  int x, y;
  while (waitTap(x, y)) {
    char c = 0;
    if (y >= KY && y < KY + 4 * KH) {
      int r = (y - KY) / KH, col = x / KW;
      if (col >= 0 && col < (int)strlen(LAYERS[layer][r])) c = LAYERS[layer][r][col];
    } else if (space.hit(x, y)) {
      c = ' ';
    } else if (shift.hit(x, y)) {
      layer = layer == 1 ? 0 : 1;
      keys(true);
    } else if (sym.hit(x, y)) {
      layer = layer == 2 ? 0 : 2;
      keys(true);
    } else if (del.hit(x, y) && len) {
      out[--len] = 0;
      field(true);
    } else if (cancel.hit(x, y)) {
      break;
    } else if (ok.hit(x, y)) {
      if (len >= minLen) return true;
      char msg[40];
      snprintf(msg, sizeof(msg), "Minimum %u caracteres", (unsigned)minLen);
      banner(msg);
      warned = true;
    }
    if (c && len + 1 < size) {
      out[len++] = c;
      if (warned) { banner(head); warned = false; }
      field(true);
    }
  }
  wipe(out, size);
  return false;
}

// ---------------------------------------------------------------- Stockage
static bool fileExists(const char* path) {
  struct stat st;
  return stat(path, &st) == 0;
}

static bool writeVerified(const char* path, const uint8_t* buf, size_t len) {
  FILE* f = fopen(path, "wb");
  if (!f) return false;
  bool ok = fwrite(buf, 1, len, f) == len;
  ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
  ok = fclose(f) == 0 && ok;
  if (!ok) return false;
  f = fopen(path, "rb");
  if (!f) return false;
  uint8_t chunk[512];
  for (size_t off = 0; ok && off < len;) {
    size_t want = min(sizeof(chunk), len - off);
    ok = fread(chunk, 1, want, f) == want && memcmp(chunk, buf + off, want) == 0;
    off += want;
  }
  ok = ok && fgetc(f) == EOF;
  fclose(f);
  return ok;
}

// Lit un fichier de taille exacte
static bool readExact(const char* path, uint8_t* buf, size_t len) {
  FILE* f = fopen(path, "rb");
  if (!f) return false;
  bool ok = fread(buf, 1, len, f) == len && fgetc(f) == EOF;
  fclose(f);
  return ok;
}

// Ecriture atomique : fichier temporaire puis renommage
static bool writeFlash(const uint8_t* buf) {
  return writeVerified(TMP_PATH, buf, V2_FILE_SIZE) && rename(TMP_PATH, VAULT_PATH) == 0;
}

// Enregistre le coffre. En cas d'echec : verrouillage, la flash fait foi
static bool commit() {
  if (!unlocked) return false;  // ne jamais ecrire un coffre efface
  uint8_t iv[12];
  esp_fill_random(iv, sizeof(iv));
  if (v2Seal(vault, vKey, vKdf, iv, fileBuf) && writeFlash(fileBuf)) return true;
  message("ERREUR", "Echec d'ecriture : modification annulee");
  lockVault();
  return false;
}

// Carte SD sur son propre bus SPI, initialise seulement le temps de l'operation
static bool sdBegin() {
  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_SD_MOSI;
  bus.miso_io_num = PIN_SD_MISO;
  bus.sclk_io_num = PIN_SD_SCK;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 4096;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
    message("Carte SD", "Bus SPI indisponible");
    return false;
  }
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI2_HOST;
  host.max_freq_khz = 10000;
  sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
  dev.gpio_cs = (gpio_num_t)PIN_SD_CS;
  dev.host_id = SPI2_HOST;
  esp_vfs_fat_sdmmc_mount_config_t cfg = {};
  cfg.format_if_mount_failed = false;
  cfg.max_files = 2;
  if (esp_vfs_fat_sdspi_mount("/sd", &host, &dev, &cfg, &sdCard) == ESP_OK) return true;
  spi_bus_free(SPI2_HOST);
  message("Carte SD", "Carte absente ou illisible (FAT32)");
  return false;
}

static void sdEnd() {
  esp_vfs_fat_sdcard_unmount("/sd", sdCard);
  spi_bus_free(SPI2_HOST);
}

static void backupSD() {
  if (!readExact(VAULT_PATH, fileBuf, V2_FILE_SIZE)) { message("ERREUR", "Coffre illisible"); return; }
  if (!sdBegin()) return;
  bool ok = true;
  if (fileExists(SD_PATH)) {
    if (fileExists(SD_OLD)) remove(SD_OLD);
    ok = rename(SD_PATH, SD_OLD) == 0;
  }
  ok = ok && writeVerified(SD_PATH, fileBuf, V2_FILE_SIZE);
  sdEnd();
  message("Carte SD", ok ? "Sauvegarde chiffree : /cydv2.bin" : "Echec de la sauvegarde");
}

static void restoreSD() {
  if (!sdBegin()) return;
  bool ok = readExact(SD_PATH, fileBuf, V2_FILE_SIZE);
  sdEnd();
  if (!ok) { message("Carte SD", "/cydv2.bin absent ou invalide"); return; }

  char master[V2_MASTER];
  if (!keyboard("MdP de la sauvegarde", master, sizeof(master), true, 1)) return;
  busy("VERIFICATION...");
  uint8_t key[32];
  KdfParams p;
  ok = v2Open(fileBuf, V2_FILE_SIZE, master, tmpVault, key, p);
  unsigned count = ok ? tmpVault.count : 0;
  wipe(master, sizeof(master));
  wipe(key, sizeof(key));
  wipe(&tmpVault, sizeof(tmpVault));
  if (!ok) { message("Restauration", "Mot de passe faux ou fichier altere"); return; }

  char msg[60];
  snprintf(msg, sizeof(msg), "Remplacer le coffre par %u entree(s) ?", count);
  if (!confirmBox("Restauration", msg)) return;
  ok = writeFlash(fileBuf);
  lockVault();
  message("Restauration", ok ? "OK. Deverrouillez le coffre." : "Echec : coffre inchange");
}

// ---------------------------------------------------------------- Cle maitre
// Regle Argon2id pour environ 3 s de calcul sur cette carte.
// Memoire reduite seulement si 2 passes depasseraient 5 s ou si l'allocation echoue
static bool newKdf(KdfParams& p) {
  static const uint32_t MEMS[] = {ARGON_MEM_KIB, ARGON_MEM_KIB / 2, 512};
  esp_fill_random(p.salt, sizeof(p.salt));
  uint8_t k[32];
  bool found = false;
  for (uint32_t mem : MEMS) {
    KdfParams t = p;
    t.memKiB = mem;
    t.ops = 1;
    uint32_t t0 = msNow();
    bool ok = v2Derive("etalonnage", t, k);
    uint32_t dt = max<uint32_t>(1, msNow() - t0);
    wipe(k, sizeof(k));
    if (!ok) continue;
    t.ops = constrain(3000 / dt, ARGON_OPS_MIN, 10u);
    p = t;
    found = true;
    if (dt * ARGON_OPS_MIN <= 5000) break;
  }
  return found;
}

// Chiffre "data" avec un nouveau sel et ecrit en flash. La cle reste dans vKey
static bool sealNew(const char* master) {
  KdfParams p;
  if (!newKdf(p) || !v2Derive(master, p, vKey)) return false;
  vKdf = p;
  unlocked = true;
  return commit();
}

// Tri par insertion sur place : une seule copie temporaire, effacee ensuite
static void sortVault(Vault2& v) {
  static Item tmp;
  for (int i = 1; i < v.count; i++) {
    tmp = v.e[i];
    int j = i - 1;
    while (j >= 0 && strcasecmp(v.e[j].name, tmp.name) > 0) {
      v.e[j + 1] = v.e[j];
      j--;
    }
    v.e[j + 1] = tmp;
  }
  wipe(&tmp, sizeof(tmp));
}

// Import d'un coffre de la version CYD (format v1, PBKDF2)
static void importV1() {
  constexpr size_t V1_SIZE = VAULT_FILE_SIZE;
  if (!sdBegin()) return;
  bool ok = readExact(SD_V1, fileBuf, V1_SIZE);
  sdEnd();
  if (!ok) { message("Import CYD", "/cydvault.bin absent ou invalide"); return; }

  char master[V2_MASTER];
  if (!keyboard("MdP du coffre CYD", master, sizeof(master), true, 1)) return;
  busy("VERIFICATION...");
  uint8_t key[32], salt[16];
  uint32_t iter;
  ok = vaultOpen(fileBuf, V1_SIZE, master, v1Tmp, key, salt, iter);
  wipe(key, sizeof(key));
  if (!ok) {
    wipe(master, sizeof(master));
    message("Import CYD", "Mot de passe faux ou fichier altere");
    return;
  }
  v1ToV2(v1Tmp, tmpVault, nowStamp());
  wipe(&v1Tmp, sizeof(v1Tmp));

  char msg[64];
  snprintf(msg, sizeof(msg), "Remplacer le coffre par %u entree(s) ?", (unsigned)tmpVault.count);
  if (!confirmBox("Import CYD", msg)) {
    wipe(master, sizeof(master));
    wipe(&tmpVault, sizeof(tmpVault));
    return;
  }
  // Meme mot de passe maitre, rechiffre en Argon2id
  busy("CHIFFREMENT...");
  lockVault();
  vault = tmpVault;
  wipe(&tmpVault, sizeof(tmpVault));
  sortVault(vault);
  ok = sealNew(master);
  wipe(master, sizeof(master));
  lockVault();
  message("Import CYD", ok ? "OK. Meme mot de passe maitre." : "Echec : coffre inchange");
}

static bool newMaster(char* master, size_t size) {
  char again[V2_MASTER];
  if (!keyboard("Nouveau MdP maitre", master, size, true, MIN_MASTER)) return false;
  if (!keyboard("Confirmez", again, sizeof(again), true, MIN_MASTER)) return false;
  bool same = strcmp(master, again) == 0;
  wipe(again, sizeof(again));
  if (!same) {
    wipe(master, size);
    message("Erreur", "Les deux saisies sont differentes");
  }
  return same;
}

static void createVault() {
  message("Attention", "MdP maitre oublie = coffre perdu");
  char master[V2_MASTER];
  if (!newMaster(master, sizeof(master))) return;
  busy("CREATION...");
  lockVault();
  memset(&vault, 0, sizeof(vault));
  bool ok = sealNew(master);
  wipe(master, sizeof(master));
  if (!ok) {
    lockVault();
    message("ERREUR", "Creation impossible");
  }
}

static void saveFails(uint32_t n) {
  nvs_set_u32(prefs, "fails", n);
  nvs_commit(prefs);
}

static void unlockVault() {
  char master[V2_MASTER];
  if (!keyboard("Mot de passe maitre", master, sizeof(master), true, 1)) return;

  // Delai croissant a partir de 3 echecs, conserve apres redemarrage
  uint32_t fails = 0;
  nvs_get_u32(prefs, "fails", &fails);  // reste a 0 si absent
  if (fails >= 3) {
    uint32_t wait = std::min<uint32_t>(300, 5u << std::min<uint32_t>(fails - 3, 6));
    title("ACCES BLOQUE");
    panel("ANTI-FORCE BRUTE", "Trop d'essais : patientez", true);
    for (; wait; wait--) {
      char msg[16];
      snprintf(msg, sizeof(msg), "%u s", (unsigned)wait);
      beginDraw(epd_mode_t::epd_fastest);
      lcd.fillRect(330, 350, 300, 90, C_WHITE);
      text(msg, W / 2, 395, F_HUGE, textdatum_t::middle_center);
      flush();
      sleepMs(1000);
    }
    lastTouch = msNow();
  }
  saveFails(fails + 1);  // compte avant l'essai
  busy("DECHIFFREMENT...");
  bool ok = readExact(VAULT_PATH, fileBuf, V2_FILE_SIZE) &&
            v2Open(fileBuf, V2_FILE_SIZE, master, vault, vKey, vKdf);
  wipe(master, sizeof(master));
  lastTouch = msNow();
  if (ok) {
    unlocked = true;
    saveFails(0);
  } else {
    wipe(&vault, sizeof(vault));
    message("Refuse", "Mot de passe faux ou coffre altere");
  }
}

static void changeMaster() {
  char master[V2_MASTER];
  if (!keyboard("MdP maitre actuel", master, sizeof(master), true, 1)) return;
  busy("VERIFICATION...");
  uint8_t key[32];
  bool ok = v2Derive(master, vKdf, key) && memcmp(key, vKey, 32) == 0;
  wipe(master, sizeof(master));
  wipe(key, sizeof(key));
  if (!ok) { message("Refuse", "Mot de passe actuel faux"); return; }
  if (!newMaster(master, sizeof(master)) || !unlocked) { wipe(master, sizeof(master)); return; }
  busy("CHIFFREMENT...");
  ok = sealNew(master);
  wipe(master, sizeof(master));
  if (!ok) { lockVault(); return; }
  message("OK", "Refaites une sauvegarde SD");
}

// ---------------------------------------------------------------- Generateur
// Tirage sans biais dans [0, n[
static uint32_t randBelow(uint32_t n) {
  uint32_t limit = UINT32_MAX - UINT32_MAX % n;
  uint32_t r;
  do r = esp_random();
  while (r >= limit);
  return r % n;
}

static const char* SETS[4] = {"abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
                              "0123456789", "!@#$%^&*()-_=+[]{};:,.?"};

// Renvoie la taille de l'alphabet utilise
static size_t generate(char* out, int len, uint8_t mask, bool noAmbiguous) {
  char pool[100];
  uint8_t cls[100];
  size_t n = 0;
  for (int s = 0; s < 4; s++) {
    if (!(mask & (1 << s))) continue;
    for (const char* p = SETS[s]; *p; p++) {
      if (noAmbiguous && strchr("O0oIl1", *p)) continue;
      pool[n] = *p;
      cls[n++] = 1 << s;
    }
  }
  uint8_t seen;
  do {  // rejet tant que chaque famille choisie n'est pas presente
    seen = 0;
    for (int i = 0; i < len; i++) {
      uint32_t k = randBelow(n);
      out[i] = pool[k];
      seen |= cls[k];
    }
  } while (seen != mask);
  out[len] = 0;
  return n;
}

// Liste EFF de 7776 mots (un par ligne), integree au firmware
#ifndef PAPER_SIM
extern const char WORDS_START[] asm("_binary_wordlist_eff_txt_start");
extern const char WORDS_END[] asm("_binary_wordlist_eff_txt_end");
#endif
constexpr uint32_t WORD_COUNT = 7776;

static size_t nthWord(uint32_t k, char* out, size_t max) {
  const char* p = WORDS_START;
  for (uint32_t i = 0; i < k && p < WORDS_END; p++)
    if (*p == '\n') i++;
  size_t n = 0;
  while (p < WORDS_END && *p != '\n' && *p && n + 1 < max) out[n++] = *p++;
  out[n] = 0;
  return n;
}

static const char* SEPS[4] = {"-", ".", "_", " "};

// Phrase de passe Diceware. Renvoie l'entropie en bits
static int generatePhrase(char* out, size_t size, int words, int sep, bool caps, bool digit) {
  char w[16];
  size_t len = 0;
  int digitAt = digit ? (int)randBelow(words) : -1;
  out[0] = 0;
  for (int i = 0; i < words; i++) {
    size_t n = nthWord(randBelow(WORD_COUNT), w, sizeof(w));
    if (caps && n) w[0] = (char)toupper((unsigned char)w[0]);
    if (i) len = strlcat(out, SEPS[sep], size);
    len = strlcat(out, w, size);
    if (i == digitAt && len + 1 < size) {
      out[len++] = (char)('0' + randBelow(10));
      out[len] = 0;
    }
  }
  wipe(w, sizeof(w));
  float bits = words * log2f((float)WORD_COUNT);
  if (digit) bits += log2f(10.0f) + log2f((float)words);
  return (int)bits;
}

static bool addEntry(const char* password);

// replace >= 0 : nouveau mot de passe pour cette entree
static void generatorScreen(int replace = -1) {
  static bool phrase = false;
  static int len = 20, words = 6, sep = 0;
  static uint8_t mask = 0x0F;
  static bool noAmbiguous = true, caps = true, digit = true;
  const char* LABELS[4] = {"a-z", "A-Z", "0-9", "#$&"};
  const Btn tabC{8, 66, 300, 64}, tabP{308, 66, 300, 64};
  const Btn m4{8, 330, 110, 70}, m1{118, 330, 110, 70}, p1{378, 330, 110, 70},
      p4{488, 330, 110, 70};
  const Btn back{8, 452, 300, 80}, again{326, 452, 300, 80}, save{644, 452, 308, 80};
  char pwd[V2_PWD];
  int bits = 0;
  auto regen = [&]() {
    if (phrase) {
      bits = generatePhrase(pwd, sizeof(pwd), words, sep, caps, digit);
    } else {
      size_t pool = generate(pwd, len, mask, noAmbiguous);
      bits = (int)(len * log2f((float)pool));
    }
  };
  regen();
  int x, y;
  while (unlocked) {
    char info[48];
    snprintf(info, sizeof(info), replace >= 0 ? "NOUVEAU MDP ~%d bits" : "GENERATEUR ~%d bits",
             bits);
    title(info);
    drawBtn(tabC, "CARACTERES", phrase ? T_OFF : T_ON);
    drawBtn(tabP, "PHRASE", phrase ? T_ON : T_OFF);
    // Jauge de robustesse (pleine a 128 bits) : 3 niveaux par la texture
    int gw = min(bits, 128) * 330 / 128;
    lcd.drawRect(620, 84, 332, 28, C_BLACK);
    lcd.fillRect(621, 85, gw, 26, bits < 60 ? C_GRAY : bits < 90 ? C_DARK : C_BLACK);
    text(bits < 60 ? "FAIBLE" : bits < 90 ? "CORRECT" : "FORT", 786, 126, F_SMALL,
         textdatum_t::middle_center, C_DARK);
    frame(8, 140, 944, 180, C_DARK, C_WHITE, 2);
    groupedPwd(pwd, 26, 156, 908, phrase);

    drawBtn(m4, "-4");
    drawBtn(m1, "-1");
    drawBtn(p1, "+1");
    drawBtn(p4, "+4");
    snprintf(info, sizeof(info), phrase ? "%d mots" : "%d car.", phrase ? words : len);
    text(info, 298, 365, F_BIG, textdatum_t::middle_center);
    if (phrase) {
      char s[24];
      snprintf(s, sizeof(s), "SEP. [ %s ]", sep == 3 ? "esp" : SEPS[sep]);
      drawBtn(Btn{608, 330, 344, 70}, s, T_NAV);
      drawBtn(Btn{8, 402, 472, 48}, caps ? "[x] MAJUSCULES" : "[ ] MAJUSCULES", caps ? T_ON : T_OFF);
      drawBtn(Btn{480, 402, 472, 48}, digit ? "[x] UN CHIFFRE" : "[ ] UN CHIFFRE",
              digit ? T_ON : T_OFF);
    } else {
      drawBtn(Btn{608, 330, 344, 70}, noAmbiguous ? "[x] SANS O0 Il1" : "[ ] SANS O0 Il1",
              noAmbiguous ? T_ON : T_OFF);
      for (int s = 0; s < 4; s++)
        drawBtn(Btn{8 + s * 236, 402, 236, 48}, LABELS[s], mask & (1 << s) ? T_ON : T_OFF);
    }
    drawBtn(back, "RETOUR", T_NAV);
    drawBtn(again, "NOUVEAU", T_NAV);
    drawBtn(save, replace >= 0 ? "REMPLACER" : "GARDER", T_ON);
    if (!waitTap(x, y)) break;

    bool re = false;
    if (back.hit(x, y)) break;
    if (save.hit(x, y)) {
      if (replace >= 0) {
        if (!confirmBox("Remplacer ?", "L'ancien mot de passe sera perdu")) continue;
        if (!unlocked) break;
        Item& e = vault.e[replace];
        strlcpy(e.pwd, pwd, sizeof(e.pwd));
        e.changed = nowStamp();
        if (commit()) message("OK", "Mot de passe remplace");
        break;
      }
      if (addEntry(pwd)) break;
      continue;
    }
    if (tabC.hit(x, y) && phrase) { phrase = false; re = true; }
    if (tabP.hit(x, y) && !phrase) { phrase = true; re = true; }
    int step = m4.hit(x, y) ? -4 : m1.hit(x, y) ? -1 : p1.hit(x, y) ? 1 : p4.hit(x, y) ? 4 : 0;
    if (step) {
      if (phrase) words = constrain(words + step, 4, 8);
      else len = constrain(len + step, 8, 64);
      re = true;
    }
    if (Btn{608, 330, 344, 70}.hit(x, y)) {
      if (phrase) sep = (sep + 1) % 4;
      else noAmbiguous = !noAmbiguous;
      re = true;
    }
    if (y >= 402 && y < 450) {
      if (phrase) {
        if (x < 480) caps = !caps;
        else digit = !digit;
        re = true;
      } else {
        uint8_t m = mask ^ (1 << constrain((x - 8) / 236, 0, 3));
        if (m) { mask = m; re = true; }
      }
    }
    if (again.hit(x, y)) re = true;
    if (re) regen();
  }
  wipe(pwd, sizeof(pwd));
}

// ---------------------------------------------------------------- Entrees
static int insertSorted(const Item& e) {
  int pos = 0;
  while (pos < vault.count && strcasecmp(vault.e[pos].name, e.name) <= 0) pos++;
  for (int i = vault.count; i > pos; i--) vault.e[i] = vault.e[i - 1];
  vault.e[pos] = e;
  vault.count++;
  return pos;
}

// password == nullptr : saisie manuelle
static bool addEntry(const char* password) {
  if (vault.count >= V2_MAX) { message("Coffre plein", "Supprimez une entree"); return false; }
  Item e;
  memset(&e, 0, sizeof(e));
  e.digits = 6;
  e.period = 30;
  bool ok = keyboard("Nom du site", e.name, sizeof(e.name), false, 1) &&
            keyboard("Identifiant (option)", e.user, sizeof(e.user), false, 0);
  if (ok) {
    if (password) strlcpy(e.pwd, password, sizeof(e.pwd));
    else ok = keyboard("Mot de passe", e.pwd, sizeof(e.pwd), false, 1);
  }
  if (ok && unlocked) {
    e.created = e.changed = nowStamp();
    insertSorted(e);
    ok = commit();
    if (ok) message("OK", "Entree enregistree");
  }
  wipe(&e, sizeof(e));
  return ok;
}

static void totpScreen(int index);
static void usbScreen(int index);
static bool needClock();

static bool addTotp(Item& e) {
  char b32[100];
  if (!keyboard("Cle 2FA (Base32)", b32, sizeof(b32), false, 16)) return false;
  uint8_t key[V2_TOTP];
  int n = base32Decode(b32, key, sizeof(key));
  wipe(b32, sizeof(b32));
  if (n < 10) {
    wipe(key, sizeof(key));
    message("2FA", "Cle invalide (lettres A-Z et chiffres 2-7)");
    return false;
  }
  if (!unlocked) { wipe(key, sizeof(key)); return false; }
  memcpy(e.totp, key, n);
  e.totpLen = (uint8_t)n;
  e.digits = 6;
  e.period = 30;
  wipe(key, sizeof(key));
  return commit();
}

static void showEntry(int index) {
  bool visible = false;
  const Btn back{8, 452, 148, 80}, view{158, 452, 160, 80}, otp{320, 452, 124, 80},
      usb{446, 452, 124, 80}, change{572, 452, 200, 80}, remove{774, 452, 178, 80};
  int x, y;
  while (unlocked && index < vault.count) {
    Item& e = vault.e[index];
    title(e.name);
    text("IDENTIFIANT", 24, 86, F_UIB, textdatum_t::middle_left, C_DARK);
    text(e.user[0] ? e.user : "-", 24, 126, fit(e.user, 912, F_BIG), textdatum_t::middle_left);
    text("MOT DE PASSE", 24, 180, F_UIB, textdatum_t::middle_left, C_DARK);
    if (visible) groupedPwd(e.pwd, 24, 206, 912, strlen(e.pwd) > 24 && strpbrk(e.pwd, "-._ "));
    else text("**** **** ****", 24, 230, F_MONO, textdatum_t::middle_left);

    char d1[40], age[16], info[96];
    formatAge(e.changed, age, sizeof(age));
    if (e.changed) {
      formatDate(e.changed, d1, sizeof(d1));
      snprintf(info, sizeof(info), "Mot de passe du %s (il y a %s)", d1, age);
    } else {
      strlcpy(info, "Date du mot de passe inconnue", sizeof(info));
    }
    text(info, 24, 360, F_UI, textdatum_t::middle_left, C_DARK);
    if (e.changed && clockValid() && (uint32_t)time(nullptr) - e.changed > OLD_DAYS * 86400)
      text("> A CHANGER : plus d'un an", 24, 400, F_UIB, textdatum_t::middle_left);
    if (e.totpLen) text("2FA ACTIVE", 936, 360, F_UIB, textdatum_t::middle_right);

    drawBtn(back, "RETOUR", T_NAV, F_UIB);
    drawBtn(view, visible ? "CACHER" : "VOIR", T_GO, F_UIB);
    drawBtn(otp, "2FA", e.totpLen ? T_ON : T_GO, F_UIB);
    drawBtn(usb, "USB", T_GO, F_UIB);
    drawBtn(change, "CHANGER", T_GO, F_UIB);
    drawBtn(remove, "SUPPR.", T_DANGER, F_UIB);
    if (!waitTap(x, y)) return;
    if (back.hit(x, y)) return;
    if (usb.hit(x, y)) usbScreen(index);
    if (view.hit(x, y)) visible = !visible;
    if (otp.hit(x, y)) {
      if (vault.e[index].totpLen) totpScreen(index);
      else addTotp(vault.e[index]);
    }
    if (change.hit(x, y)) {
      int c = choiceBox("Changer le mot de passe", "Nouveau mot de passe :", "GENERER", "SAISIR");
      if (c == 1) generatorScreen(index);
      if (c == 2) {
        char pwd[V2_PWD];
        if (keyboard("Nouveau mot de passe", pwd, sizeof(pwd), false, 1) && unlocked) {
          strlcpy(vault.e[index].pwd, pwd, sizeof(vault.e[index].pwd));
          vault.e[index].changed = nowStamp();
          commit();
        }
        wipe(pwd, sizeof(pwd));
      }
    }
    if (remove.hit(x, y) && confirmBox("Supprimer ?", "Suppression definitive") && unlocked) {
      for (int i = index; i < vault.count - 1; i++) vault.e[i] = vault.e[i + 1];
      wipe(&vault.e[--vault.count], sizeof(Item));
      commit();
      return;
    }
  }
}

// ---------------------------------------------------------------- Saisie USB
// La carte se presente comme un clavier USB et tape dans le champ actif du PC (AZERTY francais).
// Le port USB quitte alors son role de console et de flash : redemarrage en fin d'utilisation
static void usbFinish() {
  if (!usbkb::installed_()) return;
  lockVault();
  title("REDEMARRAGE");
  centered("Retour du port USB en mode normal", 270, F_BIG, C_DARK);
  flush();
  lcd.waitDisplay();
  esp_restart();
}

static int32_t currentCode(const Item& e) {
  return totpCode(e.totp, e.totpLen, (uint64_t)time(nullptr) / e.period, e.digits);
}

static void usbScreen(int index) {
  static bool enter = false;
  const Btn bPwd{8, 130, 472, 90}, bUser{480, 130, 472, 90}, bBoth{8, 228, 472, 90},
      bOtp{480, 228, 472, 90}, bEnter{8, 332, 944, 64}, back{8, 452, 300, 80};
  int x, y;
  while (unlocked && index < vault.count) {
    const Item& e = vault.e[index];
    bool hasUser = e.user[0] != 0;
    char head[48];
    snprintf(head, sizeof(head), "USB : %s", e.name);
    title(head);
    text("La carte tape le texte dans le champ actif du PC (clavier AZERTY francais).", 24, 96,
         F_UI, textdatum_t::middle_left, C_DARK);
    drawBtn(bPwd, "MOT DE PASSE", T_ON, F_UIB);
    drawBtn(bUser, "IDENTIFIANT", hasUser ? T_GO : T_OFF, F_UIB);
    drawBtn(bBoth, "IDENTIFIANT + TAB + MDP", hasUser ? T_GO : T_OFF, F_UIB);
    drawBtn(bOtp, "CODE 2FA", e.totpLen ? T_GO : T_OFF, F_UIB);
    drawBtn(bEnter, enter ? "[x] TOUCHE ENTREE A LA FIN" : "[ ] TOUCHE ENTREE A LA FIN",
            enter ? T_ON : T_OFF, F_UIB);
    drawBtn(back, usbkb::installed_() ? "TERMINER" : "RETOUR", T_NAV);
    text("Un PC infecte peut enregistrer les frappes. La carte redemarre apres usage.", 24, 424,
         F_UI, textdatum_t::middle_left, C_DARK);
    if (!waitTap(x, y) || back.hit(x, y)) { usbFinish(); return; }
    if (bEnter.hit(x, y)) { enter = !enter; continue; }
    int what = bPwd.hit(x, y) ? 1 : (hasUser && bUser.hit(x, y)) ? 2 : (hasUser && bBoth.hit(x, y)) ? 3
             : (e.totpLen && bOtp.hit(x, y)) ? 4 : 0;
    if (!what || (what == 4 && !needClock())) continue;

    if (!usbkb::installed_() &&
        !confirmBox("Saisie USB", "Le port USB devient un clavier jusqu'au redemarrage"))
      continue;
    title("CONNEXION USB");
    centered("Branchez la carte au PC avec un cable USB de donnees", 250, F_BIG, C_DARK);
    flush();
    if (!usbkb::begin(15000)) {
      message("Saisie USB", "PC non detecte : verifiez le cable");
      usbFinish();
      return;
    }
    if (usbkb::capsLock() &&
        !(confirmBox("Verr. Maj actif", "Desactivez Verr. Maj sur le PC, puis OUI") && !usbkb::capsLock()))
      continue;

    // Compte a rebours : le temps de cliquer dans le bon champ du PC
    const Btn cancel{330, 420, 300, 90};
    title("SAISIE USB");
    centered("Cliquez dans le champ du PC qui doit recevoir le texte", 130, F_BIG, C_DARK);
    drawBtn(cancel, "ANNULER", T_DANGER);
    bool go = true;
    for (int sec = 3; sec > 0 && go; sec--) {
      char n[4];
      snprintf(n, sizeof(n), "%d", sec);
      beginDraw(epd_mode_t::epd_fastest);
      lcd.fillRect(380, 200, 200, 180, C_WHITE);
      lcd.setFont(F_HUGE);
      lcd.setTextSize(3);
      lcd.setTextDatum(textdatum_t::middle_center);
      lcd.setTextColor(C_BLACK, C_WHITE);
      lcd.drawString(n, W / 2, 290);
      lcd.setTextSize(1);
      flush();
      uint32_t t0 = msNow();
      while (go && msNow() - t0 < 1000) {
        int r = waitTapFor(x, y, 1000 - (msNow() - t0));
        if (r < 0) { usbFinish(); return; }
        if (r > 0 && cancel.hit(x, y)) go = false;
      }
    }
    if (!go || !unlocked) continue;

    char buf[V2_USER + V2_PWD + 4];
    buf[0] = 0;
    if (what == 1) strlcpy(buf, e.pwd, sizeof(buf));
    if (what == 2) strlcpy(buf, e.user, sizeof(buf));
    if (what == 3) snprintf(buf, sizeof(buf), "%s\t%s", e.user, e.pwd);
    if (what == 4) snprintf(buf, sizeof(buf), "%0*ld", (int)constrain(e.digits, 6, 8),
                            (long)(currentCode(e) % 100000000));
    int skipped = 0;
    int sent = usbkb::type(buf, skipped);
    int len = (int)strlen(buf);
    wipe(buf, sizeof(buf));
    if (enter && sent + skipped == len) usbkb::key(KEY_ENTER);
    char msg[64];
    if (sent + skipped < len) snprintf(msg, sizeof(msg), "Interrompu : %d/%d caracteres", sent, len);
    else if (skipped) snprintf(msg, sizeof(msg), "%d envoye(s), %d caractere(s) impossible(s)", sent, skipped);
    else snprintf(msg, sizeof(msg), "%d caractere(s) envoye(s)", sent);
    message("Saisie USB", msg);
  }
  usbFinish();
}

static void listScreen() {
  constexpr int ROWS = 6, PER_PAGE = 12, RH = 56, LY = 66, AY = 408;
  static const char* ALPHA = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  int page = 0;
  const Btn back{8, 466, 300, 70}, prev{560, 466, 190, 70}, next{760, 466, 192, 70};
  int x, y;
  while (unlocked) {
    int pages = max(1, (vault.count + PER_PAGE - 1) / PER_PAGE);
    page = constrain(page, 0, pages - 1);
    char head[40];
    snprintf(head, sizeof(head), "COFFRE  %d/%d  (%u)", page + 1, pages, (unsigned)vault.count);
    title(head);
    if (!vault.count) centered("COFFRE VIDE", 230, F_HUGE, C_GRAY);
    for (int i = 0; i < PER_PAGE && page * PER_PAGE + i < vault.count; i++) {
      const Item& e = vault.e[page * PER_PAGE + i];
      char tag[24], age[16];
      formatAge(e.changed, age, sizeof(age));
      snprintf(tag, sizeof(tag), "%s%s", e.totpLen ? "2FA " : "", age);
      menuBtn(Btn{8 + (i / ROWS) * 472, LY + (i % ROWS) * RH, 472, RH}, e.name, T_GO, tag);
    }
    // Acces direct par initiale
    for (int i = 0; i < 27; i++) {
      char l[2] = {ALPHA[i], 0};
      int lx = 8 + i * 35;
      lcd.drawRect(lx, AY, 35, 50, C_GRAY);
      text(l, lx + 18, AY + 25, F_UIB, textdatum_t::middle_center, C_DARK);
    }
    drawBtn(back, "RETOUR", T_NAV);
    drawBtn(prev, "<", T_NAV);
    drawBtn(next, ">", T_NAV);
    snprintf(head, sizeof(head), "%d / %d", page + 1, pages);
    text(head, 434, 501, F_BIG, textdatum_t::middle_center);
    if (!waitTap(x, y)) return;
    if (back.hit(x, y)) return;
    if (prev.hit(x, y)) page--;
    if (next.hit(x, y)) page++;
    if (y >= AY && y < AY + 50 && x >= 8 && x < 8 + 27 * 35) {
      char l = ALPHA[(x - 8) / 35];
      int idx = 0;  // '#' : debut de liste (chiffres et symboles sont tries en tete)
      if (l != '#')
        while (idx < vault.count && toupper((unsigned char)vault.e[idx].name[0]) < l) idx++;
      if (idx < vault.count) page = idx / PER_PAGE;
    }
    if (y >= LY && y < LY + ROWS * RH && x >= 8 && x < 952) {
      int idx = page * PER_PAGE + ((x - 8) / 472) * ROWS + (y - LY) / RH;
      if (idx < vault.count) showEntry(idx);
    }
  }
}

// ---------------------------------------------------------------- 2FA
static void formatCode(int32_t code, int digits, char* out, size_t n) {
  if (code < 0) { strlcpy(out, "------", n); return; }
  char raw[24];
  digits = constrain(digits, 6, 8);
  snprintf(raw, sizeof(raw), "%0*ld", digits, (long)(code % 100000000));
  int half = digits / 2;  // "123 456"
  snprintf(out, n, "%.*s %s", half, raw, raw + half);
}

static bool needClock() {
  if (clockValid()) return true;
  message("Horloge", "Reglez la date et l'heure (REGLAGES)");
  return false;
}

// Barre du temps restant, mise a jour rapide et partielle
static void countdown(int x, int y, int w, int remain, int period) {
  beginDraw(epd_mode_t::epd_fastest);
  lcd.fillRect(x, y, w, 24, C_WHITE);
  lcd.drawRect(x, y, w, 24, C_BLACK);
  lcd.fillRect(x + 2, y + 2, (w - 4) * remain / period, 20, C_BLACK);
  char s[8];
  snprintf(s, sizeof(s), "%2d s", remain);
  lcd.fillRect(x + w + 8, y - 4, 80, 32, C_WHITE);
  text(s, x + w + 12, y + 12, F_UIB, textdatum_t::middle_left);
  flush();
}

static void totpScreen(int index) {
  if (!needClock()) return;
  const Btn back{8, 452, 300, 80}, remove{652, 452, 300, 80};
  int x, y;
  while (unlocked && index < vault.count && vault.e[index].totpLen) {
    const Item& e = vault.e[index];
    int64_t now = time(nullptr);
    uint64_t counter = (uint64_t)now / e.period;
    char cur[16], nxt[16];
    formatCode(totpCode(e.totp, e.totpLen, counter, e.digits), e.digits, cur, sizeof(cur));
    formatCode(totpCode(e.totp, e.totpLen, counter + 1, e.digits), e.digits, nxt, sizeof(nxt));
    title(e.name);
    text("CODE 2FA", 24, 90, F_UIB, textdatum_t::middle_left, C_DARK);
    lcd.setFont(F_CODE);
    lcd.setTextSize(2);
    lcd.setTextDatum(textdatum_t::middle_center);
    lcd.setTextColor(C_BLACK, C_WHITE);
    lcd.drawString(cur, W / 2, 200);
    lcd.setTextSize(1);
    char s[40];
    snprintf(s, sizeof(s), "Suivant : %s", nxt);
    text(s, W / 2, 380, F_BIG, textdatum_t::middle_center, C_DARK);
    drawBtn(back, "RETOUR", T_NAV);
    drawBtn(remove, "SUPPR. 2FA", T_DANGER);
    wipe(cur, sizeof(cur));
    wipe(nxt, sizeof(nxt));
    // Mise a jour toutes les 5 s, nouvel ecran au changement de code
    for (;;) {
      now = time(nullptr);
      if ((uint64_t)now / e.period != counter) break;
      int remain = (int)(e.period - now % e.period);
      countdown(230, 310, 400, remain, e.period);
      int r = waitTapFor(x, y, min(5000, remain * 1000));
      if (r < 0) return;
      if (r == 0) continue;
      if (back.hit(x, y)) return;
      if (remove.hit(x, y)) {
        if (confirmBox("Supprimer la 2FA ?", "Gardez les codes de secours du site") && unlocked) {
          Item& m = vault.e[index];
          wipe(m.totp, sizeof(m.totp));
          m.totpLen = 0;
          commit();
        }
        return;
      }
    }
  }
}

// Tous les codes 2FA sur un ecran
static void codesScreen() {
  if (!needClock()) return;
  constexpr int PER_PAGE = 10, RH = 74, LY = 104;
  int idx[V2_MAX];
  int n = 0;
  for (int i = 0; i < vault.count; i++)
    if (vault.e[i].totpLen) idx[n++] = i;
  if (!n) { message("Codes 2FA", "Aucune entree avec 2FA (ouvrez une entree)"); return; }
  int page = 0;
  const Btn back{8, 466, 300, 70}, prev{560, 466, 190, 70}, next{760, 466, 192, 70};
  int x, y;
  while (unlocked) {
    int pages = (n + PER_PAGE - 1) / PER_PAGE;
    page = constrain(page, 0, pages - 1);
    int64_t now = time(nullptr);
    uint64_t counter = (uint64_t)now / 30;
    title("CODES 2FA");
    for (int k = 0; k < PER_PAGE && page * PER_PAGE + k < n; k++) {
      const Item& e = vault.e[idx[page * PER_PAGE + k]];
      int bx = 8 + (k / 5) * 476, by = LY + (k % 5) * RH;
      char code[16];
      formatCode(totpCode(e.totp, e.totpLen, (uint64_t)now / e.period, e.digits), e.digits, code,
                 sizeof(code));
      lcd.drawFastHLine(bx, by + RH - 2, 466, C_LIGHT);
      text(e.name, bx + 8, by + RH / 2, fit(e.name, 210, F_UIB), textdatum_t::middle_left);
      text(code, bx + 458, by + RH / 2, F_MONO, textdatum_t::middle_right);
      wipe(code, sizeof(code));
    }
    drawBtn(back, "RETOUR", T_NAV);
    if (pages > 1) {
      drawBtn(prev, "<", T_NAV);
      drawBtn(next, ">", T_NAV);
    }
    for (;;) {
      now = time(nullptr);
      if ((uint64_t)now / 30 != counter) break;
      int remain = (int)(30 - now % 30);
      countdown(240, 72, 380, remain, 30);
      int r = waitTapFor(x, y, min(5000, remain * 1000));
      if (r < 0) return;
      if (r == 0) continue;
      if (back.hit(x, y)) return;
      if (pages > 1 && prev.hit(x, y)) { page--; break; }
      if (pages > 1 && next.hit(x, y)) { page++; break; }
    }
  }
}

// ---------------------------------------------------------------- Reglages
static void saveTz() {
  nvs_set_i32(prefs, "tz", tzMin);
  nvs_set_u8(prefs, "dst", euDst);
  nvs_commit(prefs);
}

// Saisie de l'heure locale, convertie en UTC pour l'horloge et les codes 2FA
static void clockScreen() {
  int y, mo, d, h, mi;
  int64_t l = toLocal(clockValid() ? time(nullptr) : 1767225600);  // 01/01/2026 par defaut
  civilFromDays(l / 86400, y, mo, d);
  h = (int)(l % 86400 / 3600);
  mi = (int)(l % 3600 / 60);
  int tz = tzMin / 60;
  bool dst = euDst;
  const char* NAMES[6] = {"JOUR", "MOIS", "ANNEE", "HEURE", "MINUTE", "UTC"};
  const Btn cancel{8, 452, 300, 80}, ok{652, 452, 300, 80}, dstBtn{8, 372, 944, 64};
  int x, yy;
  while (true) {
    int* vals[6] = {&d, &mo, &y, &h, &mi, &tz};
    title("DATE ET HEURE");
    for (int i = 0; i < 6; i++) {
      int cx = 8 + i * 157;
      text(NAMES[i], cx + 78, 86, F_UIB, textdatum_t::middle_center, C_DARK);
      drawBtn(Btn{cx, 106, 157, 76}, "+", T_NAV);
      char v[12];
      if (i == 5) snprintf(v, sizeof(v), "%+d", tz);
      else snprintf(v, sizeof(v), i == 2 ? "%04d" : "%02d", *vals[i]);
      text(v, cx + 78, 224, F_HUGE, textdatum_t::middle_center);
      drawBtn(Btn{cx, 266, 157, 76}, "-", T_NAV);
    }
    drawBtn(dstBtn, dst ? "[x] HEURE D'ETE EUROPEENNE AUTOMATIQUE" : "[ ] HEURE D'ETE EUROPEENNE AUTOMATIQUE",
            dst ? T_ON : T_OFF);
    drawBtn(cancel, "ANNULER", T_NAV);
    drawBtn(ok, "VALIDER", T_ON);
    if (!waitTap(x, yy)) return;
    if (cancel.hit(x, yy)) return;
    if (dstBtn.hit(x, yy)) dst = !dst;
    int col = (x - 8) / 157;
    int step = (yy >= 106 && yy < 182) ? 1 : (yy >= 266 && yy < 342) ? -1 : 0;
    if (step && col >= 0 && col < 6) {
      *vals[col] += step;
      mo = (mo + 11) % 12 + 1;
      y = constrain(y, 2025, 2099);
      h = (h + 24) % 24;
      mi = (mi + 60) % 60;
      tz = constrain(tz, -12, 14);
      int dim = daysInMonth(y, mo);
      if (d < 1) d = dim;
      if (d > dim) d = col == 0 ? 1 : dim;
    }
    if (ok.hit(x, yy)) {
      tzMin = tz * 60;
      euDst = dst;
      saveTz();
      int64_t local = daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60;
      int64_t utc = local - tzMin * 60;
      if (euDst && euSummer(utc - 3600)) utc -= 3600;
      saveClock(utc);
      message("Horloge", "Date et heure enregistrees");
      return;
    }
  }
}

static void saveTouchCal() {
  nvs_set_blob(prefs, "tcal2", &tcal, sizeof(tcal));
  nvs_commit(prefs);
}

static void crossAt(int x, int y, int r, int t) {
  lcd.fillRect(x - r, y - t / 2, 2 * r + 1, t, C_BLACK);
  lcd.fillRect(x - t / 2, y - r, t, 2 * r + 1, C_BLACK);
}

// Test : une croix la ou la carte detecte le doigt. 1 = garder, 2 = recommencer, 0 = annuler
static int touchTest() {
  const Btn keep{8, 66, 300, 70}, again{330, 66, 300, 70}, cancel{652, 66, 300, 70};
  title("TEST DU TACTILE");
  drawBtn(keep, "GARDER", T_ON);
  drawBtn(again, "RECOMMENCER", T_GO);
  drawBtn(cancel, "ANNULER", T_NAV);
  centered("Touchez l'ecran : la croix doit tomber sous le doigt", 170, F_UI, C_DARK);
  // Rangees du bas du clavier, pour verifier les zones difficiles
  for (int c = 0; c < 12; c++) lcd.drawRect(c * 80 + 2, 374, 76, 72, C_LIGHT);
  for (int c = 0; c < 6; c++) lcd.drawRect(c * 160 + 2, 454, 156, 82, C_LIGHT);
  int x, y;
  while (waitTap(x, y)) {
    if (keep.hit(x, y)) return 1;
    if (again.hit(x, y)) return 2;
    if (cancel.hit(x, y)) return 0;
    beginDraw(epd_mode_t::epd_fastest);
    crossAt(x, y, 16, 3);
    char s[16];
    snprintf(s, sizeof(s), "%d,%d", x, y);
    lcd.fillRect(8, 196, 200, 30, C_WHITE);
    text(s, 16, 211, F_UIB, textdatum_t::middle_left);
    flush();
  }
  return 0;
}

// Calibration a 9 cibles (3 x 3), dont une rangee a hauteur du bas du clavier
static void calibrateTouch() {
  TouchCal old = tcal;
  int x, y;
  title("CALIBRATION");
  centered("9 cibles vont s'afficher l'une apres l'autre.", 220, F_BIG, C_DARK);
  centered("Attendez que la cible soit nette, puis touchez son centre.", 280, F_UI, C_DARK);
  centered("Touchez l'ecran pour commencer", 400, F_BIG);
  if (!waitTap(x, y)) return;
  for (;;) {
    float rx[3][3], ry[3][3];  // [rangee][colonne]
    rawTouch = true;
    waitIdle = true;
    for (int k = 0; k < 9; k++) {
      int r = k / 3, c = k % 3;
      char head[40];
      snprintf(head, sizeof(head), "CALIBRATION %d/9", k + 1);
      title(head);
      centered("Touchez le centre de la cible", r == 1 ? 420 : 300, F_BIG, C_DARK);
      lcd.drawCircle(CAL_X[c], CAL_Y[r], 24, C_BLACK);
      lcd.drawCircle(CAL_X[c], CAL_Y[r], 25, C_BLACK);
      crossAt(CAL_X[c], CAL_Y[r], 40, 3);
      lcd.fillCircle(CAL_X[c], CAL_Y[r], 4, C_BLACK);
      if (!waitTap(x, y)) { rawTouch = waitIdle = false; tcal = old; return; }
      rx[r][c] = x;
      ry[r][c] = y;
      beginDraw(epd_mode_t::epd_fastest);  // point detecte, pour information
      lcd.fillCircle(constrain(x, 0, W - 1), constrain(y, 0, H - 1), 7, C_BLACK);
      flush();
      lcd.waitDisplay();
    }
    rawTouch = waitIdle = false;
    TouchCal n;
    bool ok = true;
    for (int i = 0; i < 3; i++) {
      n.rx[i] = (rx[0][i] + rx[1][i] + rx[2][i]) / 3;  // colonne i
      n.ry[i] = (ry[i][0] + ry[i][1] + ry[i][2]) / 3;  // rangee i
      for (int j = 0; j < 3; j++) {  // cible mal touchee ou ecart improbable
        if (fabsf(rx[j][i] - n.rx[i]) > 60 || fabsf(ry[i][j] - n.ry[i]) > 60) ok = false;
        if (fabsf(rx[j][i] - CAL_X[i]) > 150 || fabsf(ry[i][j] - CAL_Y[i]) > 150) ok = false;
      }
    }
    ok = ok && n.rx[1] - n.rx[0] > 200 && n.rx[2] - n.rx[1] > 200 && n.ry[1] - n.ry[0] > 100 &&
         n.ry[2] - n.ry[1] > 100;
    if (!ok) {
      if (!confirmBox("Calibration", "Mesures incoherentes. Recommencer ?")) { tcal = old; return; }
      continue;
    }
    tcal = n;  // essai sur l'ecran de test
    int r = touchTest();
    if (r == 1) { saveTouchCal(); return; }
    tcal = old;
    if (r == 0) return;
  }
}

static void settingsScreen() {
  const Btn b[8] = {{8, 70, 472, 86},   {480, 70, 472, 86},  {8, 164, 472, 86},
                    {480, 164, 472, 86}, {8, 258, 472, 86},  {480, 258, 472, 86},
                    {8, 352, 472, 86},   {480, 352, 472, 86}};
  int x, y;
  while (unlocked) {
    title("REGLAGES");
    menuBtn(b[0], "SAUVEGARDER SUR SD", T_GO, nullptr, F_UIB);
    menuBtn(b[1], "RESTAURER DEPUIS SD", T_GO, nullptr, F_UIB);
    menuBtn(b[2], "IMPORTER COFFRE CYD", T_GO, "v1", F_UIB);
    menuBtn(b[3], "CHANGER MDP MAITRE", T_GO, nullptr, F_UIB);
    menuBtn(b[4], "DATE ET HEURE", T_GO, clockValid() ? "" : "A REGLER", F_UIB);
    menuBtn(b[5], soundOn ? "SON : OUI" : "SON : NON", T_GO, nullptr, F_UIB);
    menuBtn(b[6], "CALIBRER LE TACTILE", T_GO, nullptr, F_UIB);
    menuBtn(b[7], "RETOUR", T_NAV, nullptr, F_UIB);
    char kdf[64];
    snprintf(kdf, sizeof(kdf), "Argon2id : %u passes, %u Kio", (unsigned)vKdf.ops,
             (unsigned)vKdf.memKiB);
    char bat[56];
    int mv = batteryMv();
    if (mv) snprintf(bat, sizeof(bat), "Batterie %d mV (inst. %d)%s", mv, batNow,
                     M5.Power.isCharging() ? " charge" : "");
    else strlcpy(bat, "Batterie : mesure indisponible", sizeof(bat));
    footer(kdf, bat);
    if (!waitTap(x, y)) return;
    if (b[0].hit(x, y)) backupSD();
    else if (b[1].hit(x, y)) restoreSD();
    else if (b[2].hit(x, y)) importV1();
    else if (b[3].hit(x, y)) changeMaster();
    else if (b[4].hit(x, y)) clockScreen();
    else if (b[5].hit(x, y)) {
      soundOn = !soundOn;
      nvs_set_u8(prefs, "snd", soundOn);
      nvs_commit(prefs);
    } else if (b[6].hit(x, y)) calibrateTouch();
    else if (b[7].hit(x, y)) return;
  }
}

static void homeScreen() {
  const Btn b[6] = {{8, 72, 314, 190},  {323, 72, 314, 190},  {638, 72, 314, 190},
                    {8, 270, 314, 190}, {323, 270, 314, 190}, {638, 270, 314, 190}};
  char count[32], codes[32];
  int n2fa = 0;
  for (int i = 0; i < vault.count; i++) n2fa += vault.e[i].totpLen ? 1 : 0;
  snprintf(count, sizeof(count), "%u / %d entrees", (unsigned)vault.count, V2_MAX);
  snprintf(codes, sizeof(codes), "%d compte(s)", n2fa);
  title("CYD//VAULT");
  tile(b[0], "[01]", "GENERER", "Mot de passe ou phrase", T_GO);
  tile(b[1], "[02]", "COFFRE", count, T_GO);
  tile(b[2], "[03]", "CODES 2FA", codes, T_GO);
  tile(b[3], "[04]", "AJOUTER", "Saisie manuelle", T_GO);
  tile(b[4], "[05]", "REGLAGES", "SD, heure, import", T_NAV);
  tile(b[5], "[06]", "VERROUILLER", "Efface l'ecran", T_DANGER);
  footer("SESSION SECURISEE", "VERROUILLAGE AUTO 2:00");
  int x, y;
  if (!waitTap(x, y)) return;
  if (b[0].hit(x, y)) generatorScreen();
  else if (b[1].hit(x, y)) listScreen();
  else if (b[2].hit(x, y)) codesScreen();
  else if (b[3].hit(x, y)) addEntry(nullptr);
  else if (b[4].hit(x, y)) settingsScreen();
  else if (b[5].hit(x, y)) lockVault();
}

static void lockedScreen() {
  bool exists = fileExists(VAULT_PATH);
  const Btn primary{300, 300, 360, 90}, restore{120, 410, 340, 76}, import{500, 410, 340, 76};
  title("CYD//VAULT");
  padlock(W / 2, 140);
  centered("[ ACCES RESTREINT ]", 268, F_UIB, C_DARK);
  drawBtn(primary, exists ? "DEVERROUILLER" : "CREER UN COFFRE", T_ON);
  drawBtn(restore, "RESTAURER SD", T_NAV);
  drawBtn(import, "IMPORTER CYD v1", T_NAV);
  footer("AES-256-GCM + ARGON2ID", "HORS LIGNE");
  int x, y;
  if (!waitTap(x, y)) return;
  if (primary.hit(x, y)) exists ? unlockVault() : createVault();
  else if (restore.hit(x, y)) restoreSD();
  else if (import.hit(x, y)) importV1();
}

static void powerOffScreen() {
  forgetBtns();
  flush();
  beginDraw(epd_mode_t::epd_quality);
  lcd.fillScreen(C_WHITE);
  padlock(W / 2, 170);
  centered("CYD//VAULT", 330, F_HUGE);
  centered("ETEINT - bouton marche pour rallumer", 390, F_UI, C_DARK);
  flush();
  lcd.waitDisplay();
  M5.Power.powerOff();  // sans effet sur secteur : on reprend simplement
  lastTouch = msNow();
}

static void initHardware() {
  // WiFi/BT jamais demarres : source d'entropie materielle pour esp_random()
  bootloader_random_enable();

  auto cfg = M5.config();
  cfg.clear_display = true;  // efface une image restee sur l'encre
  cfg.internal_imu = false;
  cfg.internal_mic = false;
  cfg.internal_spk = true;
  cfg.internal_rtc = true;
  M5.begin(cfg);
  lcd.waitDisplay();  // effacement initial termine : premiere mesure au repos
  sampleBattery(true);
  if (lcd.width() < lcd.height()) lcd.setRotation(lcd.getRotation() ^ 1);  // paysage
  M5.Speaker.setVolume(80);

  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());  // reglages seuls, pas le coffre
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
  ESP_ERROR_CHECK(nvs_open("cydvault", NVS_READWRITE, &prefs));
  uint8_t u8;
  if (nvs_get_u8(prefs, "snd", &u8) == ESP_OK) soundOn = u8;
  if (nvs_get_u8(prefs, "dst", &u8) == ESP_OK) euDst = u8;
  nvs_get_i32(prefs, "tz", &tzMin);
  TouchCal c;
  size_t len = sizeof(c);
  if (nvs_get_blob(prefs, "tcal2", &c, &len) == ESP_OK && len == sizeof(c)) tcal = c;

  if (sodium_init() < 0) abort();
  initPower();
  loadClock();
}

extern "C" void app_main() {
  initHardware();
  splash();
  sleepMs(1200);

  // Jamais de formatage automatique : il effacerait le coffre
  esp_vfs_littlefs_conf_t fsConf = {};
  fsConf.base_path = "/lfs";
  fsConf.partition_label = "littlefs";
  fsConf.format_if_mount_failed = false;
  while (esp_vfs_littlefs_register(&fsConf) != ESP_OK) {
    if (confirmBox("Memoire illisible", "Formater ? Efface le coffre interne") &&
        confirmBox("Confirmer", "Effacement definitif"))
      esp_littlefs_format("littlefs");
  }

  lastTouch = msNow();
  for (;;) {
    if (unlocked) homeScreen();
    else lockedScreen();
    sleepMs(10);
  }
}
