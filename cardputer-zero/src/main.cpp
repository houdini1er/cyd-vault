// CYD Vault, edition CardputerZero : coffre-fort de mots de passe hors ligne.
// Linux (Raspberry Pi CM0), ecran 320x170, clavier physique. Meme format de coffre que
// l'edition PaperS3 (Argon2id + AES-256-GCM, 200 entrees, codes 2FA).
#include <algorithm>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <string>

#include "compat.h"
#include "platform.h"
#include "azerty_fr.h"
#include "timeutil.h"
#include "totp.h"
#include "vault2.h"

using std::max;
using std::min;
#define constrain(a, lo, hi) ((a) < (lo) ? (lo) : ((a) > (hi) ? (hi) : (a)))

static const char* VERSION = "3.0.0";
constexpr uint32_t AUTOLOCK_MS = 120000;     // verrouillage apres 2 min sans touche
constexpr uint32_t SCREEN_OFF_MS = 60000;    // ecran eteint apres 1 min verrouille
constexpr size_t MIN_MASTER = 10;
constexpr uint32_t OLD_DAYS = 365;           // mot de passe a changer apres un an
constexpr uint32_t ARGON_MEM_CZ = 16384;     // 16 Mio (maximum du format v2)

static std::string VAULT_PATH, TMP_PATH, CONF_PATH;
static const char* BACKUP_NAME = "cydv2.bin";
static const char* BACKUP_OLD = "cydv2.old";
static const char* V1_NAME = "cydvault.bin";  // sauvegarde de la version CYD

constexpr int W = plat::W, H = plat::H, HDR = 18, FOOT = 16;

static lgfx::LGFX_Sprite lcd;
static Vault2 vault;
static Vault2 tmpVault;  // restauration et import
static VaultData v1Tmp;  // import d'un coffre CYD v1
static uint8_t fileBuf[V2_FILE_SIZE];
static uint8_t vKey[32];
static KdfParams vKdf;
static bool unlocked = false;

static uint32_t fails = 0;       // essais de mot de passe faux (anti-force brute)
static bool radioOff = true;     // couper Wi-Fi et Bluetooth au demarrage
static uint32_t lastKey = 0;
static bool screenOff = false;

// ---------------------------------------------------------------- Theme (celui de la CYD)
constexpr uint32_t C_BG = 0x04070Au;
constexpr uint32_t C_GRID = 0x0B3D2Eu;
constexpr uint32_t C_MUTED = 0x1F7A5Au;
constexpr uint32_t C_GREEN = 0x00FF9Cu;
constexpr uint32_t C_GREEN_DIM = 0x003D27u;
constexpr uint32_t C_CYAN = 0x00E5FFu;
constexpr uint32_t C_RED = 0xFF2E63u;
constexpr uint32_t C_AMBER = 0xFFB000u;
constexpr uint32_t C_TEXT = 0xC8FFE8u;

static const lgfx::IFont* F_S = &fonts::DejaVu12;
static const lgfx::IFont* F_M = &fonts::DejaVu18;
static const lgfx::IFont* F_L = &fonts::DejaVu24;
static const lgfx::IFont* F_XL = &fonts::DejaVu40;
static const lgfx::IFont* F_CODE = &fonts::DejaVu56;
static const lgfx::IFont* F_MONO = &fonts::FreeMonoBold12pt7b;  // 14 px par caractere
static const lgfx::IFont* F_MONO_S = &fonts::FreeMonoBold9pt7b; // 11 px par caractere

static uint32_t msNow() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)(ts.tv_sec * 1000ULL + ts.tv_nsec / 1000000);
}

// ---------------------------------------------------------------- Securite
static void wipe(void* p, size_t n) { sodium_memzero(p, n); }

static void blank() {
  lcd.fillScreen(0);
  plat::present(lcd);
}

static void lockVault() {
  bool was = unlocked;
  wipe(&vault, sizeof(vault));
  wipe(vKey, sizeof(vKey));
  unlocked = false;
  if (was) blank();  // plus rien de sensible a l'ecran ni dans l'image en memoire
}

[[noreturn]] static void quit(int code = 0) {
  lockVault();
  wipe(&tmpVault, sizeof(tmpVault));
  wipe(&v1Tmp, sizeof(v1Tmp));
  lcd.fillScreen(0);
  plat::shutdown();
  exit(code);
}

// ---------------------------------------------------------------- Reglages
static void saveConf() {
  std::string tmp = CONF_PATH + ".tmp";
  FILE* f = fopen(tmp.c_str(), "w");
  if (!f) return;
  fprintf(f, "fails=%u\nradio_off=%d\n", (unsigned)fails, radioOff ? 1 : 0);
  fflush(f);
  fsync(fileno(f));
  fclose(f);
  rename(tmp.c_str(), CONF_PATH.c_str());
}

static void loadConf() {
  FILE* f = fopen(CONF_PATH.c_str(), "r");
  if (!f) return;
  char line[64];
  while (fgets(line, sizeof(line), f)) {
    unsigned v;
    if (sscanf(line, "fails=%u", &v) == 1) fails = v;
    if (sscanf(line, "radio_off=%u", &v) == 1) radioOff = v != 0;
  }
  fclose(f);
}

// ---------------------------------------------------------------- Heure
static bool clockValid() { return time(nullptr) > 1735689600; }  // apres le 01/01/2025
static uint32_t nowStamp() { return clockValid() ? (uint32_t)time(nullptr) : 0; }

static void formatDate(uint32_t utc, char* out, size_t n) {
  time_t t = utc;
  tm l;
  localtime_r(&t, &l);
  strftime(out, n, "%d/%m/%Y", &l);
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

static bool isOld(const Item& e) {
  return e.changed && clockValid() && (uint32_t)time(nullptr) - e.changed > OLD_DAYS * 86400;
}

// ---------------------------------------------------------------- Dessin
static void text(const char* s, int x, int y, const lgfx::IFont* f, textdatum_t datum,
                 uint32_t fg = C_TEXT, uint32_t bg = C_BG) {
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
  const lgfx::IFont* order[] = {F_XL, F_L, F_M, F_S};
  bool started = false;
  for (auto f : order) {
    if (f == big) started = true;
    if (started && textW(s, f) <= w) return f;
  }
  return F_S;
}

static void centered(const char* s, int y, const lgfx::IFont* f = F_M, uint32_t fg = C_TEXT) {
  text(s, W / 2, y, fit(s, W - 12, f), textdatum_t::middle_center, fg);
}

// Texte sur plusieurs lignes, coupe aux espaces, centre
static void wrapped(const char* s, int cy, int w, const lgfx::IFont* f, uint32_t fg, uint32_t bg) {
  char lines[4][64];
  int n = 0;
  const char* p = s;
  while (*p && n < 4) {
    int best = 0, i = 0;
    char buf[64];
    while (p[i] && i < 63) {
      buf[i] = p[i];
      buf[i + 1] = 0;
      if (textW(buf, f) > w) break;
      if (p[i + 1] == ' ' || p[i + 1] == 0) best = i + 1;
      i++;
    }
    if (!best) best = max(1, i);
    snprintf(lines[n++], sizeof(lines[0]), "%.*s", best, p);
    p += best;
    while (*p == ' ') p++;
  }
  int lh = f == F_S ? 15 : 21;
  int y = cy - (n - 1) * lh / 2;
  for (int i = 0; i < n; i++) text(lines[i], W / 2, y + i * lh, f, textdatum_t::middle_center, fg, bg);
  wipe(lines, sizeof(lines));
}

// Cadre a coins coupes (haut-gauche et bas-droite)
static void frame(int x, int y, int w, int h, uint32_t line, uint32_t fill) {
  int c = min(6, min(w, h) / 4);
  int x1 = x + w - 1, y1 = y + h - 1;
  lcd.fillRect(x, y, w, h, fill);
  lcd.fillTriangle(x, y, x + c, y, x, y + c, C_BG);
  lcd.fillTriangle(x1, y1, x1 - c, y1, x1, y1 - c, C_BG);
  lcd.drawLine(x + c, y, x1, y, line);
  lcd.drawLine(x1, y, x1, y1 - c, line);
  lcd.drawLine(x1, y1 - c, x1 - c, y1, line);
  lcd.drawLine(x1 - c, y1, x, y1, line);
  lcd.drawLine(x, y1, x, y + c, line);
  lcd.drawLine(x, y + c, x + c, y, line);
}

static void batteryIcon(int x, int y) {
  bool chg;
  int pct = plat::batteryPercent(chg);
  if (pct < 0) return;
  uint32_t c = pct <= 15 && !chg ? C_RED : C_GREEN;
  lcd.drawRect(x, y, 18, 9, c);
  lcd.fillRect(x + 18, y + 2, 2, 5, c);
  lcd.fillRect(x + 2, y + 2, 14 * pct / 100, 5, c);
  char s[8];
  snprintf(s, sizeof(s), chg ? "+%d%%" : "%d%%", pct);
  text(s, x - 3, y + 5, F_S, textdatum_t::middle_right, c, C_GRID);
}

static void header(const char* t) {
  lcd.fillRect(0, 0, W, HDR, C_GRID);
  int x = W - 24;
  batteryIcon(x, 4);
  x -= 40;
  if (clockValid()) {
    time_t now = time(nullptr);
    tm l;
    localtime_r(&now, &l);
    char clk[8];
    snprintf(clk, sizeof(clk), "%02d:%02d", l.tm_hour, l.tm_min);
    text(clk, x, HDR / 2, F_S, textdatum_t::middle_right, C_TEXT, C_GRID);
    x -= textW(clk, F_S) + 6;
  }
  // Cadenas ouvert ou ferme
  uint32_t lc = unlocked ? C_AMBER : C_GREEN;
  lcd.fillRect(x - 9, 8, 9, 7, lc);
  lcd.drawRect(x - 7, 3, 5, 6, lc);
  if (unlocked) lcd.fillRect(x - 3, 4, 2, 4, C_GRID);
  x -= 14;
  text(t, 4, HDR / 2, fit(t, x - 8, F_S), textdatum_t::middle_left, C_GREEN, C_GRID);
}

static void title(const char* t) {
  lcd.fillScreen(C_BG);
  for (int y = HDR + 12; y < H - FOOT; y += 24) lcd.drawFastHLine(0, y, W, 0x061810u);  // quadrillage
  header(t);
}

// Aide en bas d'ecran : "[ENT] ouvrir" -> touche en cyan, texte en vert sombre
static void footer(const char* hint) {
  lcd.fillRect(0, H - FOOT, W, FOOT, C_BG);
  lcd.drawFastHLine(0, H - FOOT, W, C_GRID);
  lcd.setFont(F_S);
  lcd.setTextSize(1);
  lcd.setTextDatum(textdatum_t::middle_left);
  int x = 4, y = H - FOOT / 2 + 1;
  char seg[64];
  const char* p = hint;
  while (*p) {
    bool key = *p == '[';
    if (key) p++;
    size_t n = 0;
    while (*p && n < sizeof(seg) - 1 && (key ? *p != ']' : *p != '[')) seg[n++] = *p++;
    seg[n] = 0;
    if (key && *p == ']') p++;
    lcd.setTextColor(key ? C_CYAN : C_MUTED, C_BG);
    lcd.drawString(seg, x, y);
    x += lcd.textWidth(seg);
  }
}

static void padlock(int cx, int cy, uint32_t c) {
  lcd.fillArc(cx, cy - 8, 14, 19, 180, 360, c);
  lcd.fillRect(cx - 19, cy - 8, 5, 8, c);
  lcd.fillRect(cx + 14, cy - 8, 5, 8, c);
  frame(cx - 26, cy, 52, 38, c, C_BG);
  frame(cx - 25, cy + 1, 50, 36, c, C_BG);
  lcd.fillCircle(cx, cy + 15, 5, c);
  lcd.fillRect(cx - 2, cy + 17, 5, 11, c);
}

// Boite de message centrale avec etiquette
static void box(const char* tag, const char* msg, uint32_t color) {
  frame(8, 34, W - 16, 96, color, 0x07120Eu);
  int tw = textW(tag, F_S) + 10;
  lcd.fillRect(18, 28, tw, 12, C_BG);
  text(tag, 23, 34, F_S, textdatum_t::middle_left, color);
  const lgfx::IFont* f = textW(msg, F_M) <= W - 36 ? F_M : F_S;
  wrapped(msg, 82, W - 36, f, C_TEXT, 0x07120Eu);
}

// Mot de passe a chasse fixe, par groupes de 4 (ou mot par mot pour une phrase).
// Chiffres en cyan, symboles en ambre. Renvoie le nombre de lignes
static int groupedPwd(const char* s, int x0, int y0, int maxW, bool phrase, const lgfx::IFont* f) {
  lcd.setFont(f);
  lcd.setTextSize(1);
  const int CW = lcd.textWidth("M"), LH = f == F_MONO ? 19 : 15, GAP = 6;
  int perLine = 0;
  for (int w = 0; w + 4 * CW <= maxW; w += 4 * CW + GAP) perLine += 4;
  char ch[2] = {0, 0};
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
      row = (int)(i / perLine);
      x = x0 + c * CW + (c / 4) * GAP;
      y = y0 + row * LH;
    }
    char c = s[i];
    bool digit = c >= '0' && c <= '9';
    bool alpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    ch[0] = c;
    lcd.setTextColor(digit ? C_CYAN : alpha ? C_TEXT : C_AMBER);
    if (c == ' ') lcd.fillRect(x + 2, y + LH - 5, CW - 4, 2, C_MUTED);  // espace visible
    else lcd.drawString(ch, x, y);
  }
  wipe(ch, sizeof(ch));
  return s[0] ? row + 1 : 0;
}

// Choisit la police pour que le mot de passe tienne en "lines" lignes
static const lgfx::IFont* pwdFont(const char* s, int maxW, int lines) {
  int perLine = 0;
  for (int w = 0; w + 4 * 14 <= maxW; w += 4 * 14 + 6) perLine += 4;
  return (int)strlen(s) <= perLine * lines - 4 ? F_MONO : F_MONO_S;
}

static void busy(const char* t) {
  title(t);
  box("ARGON2ID", "Calcul en cours...", C_CYAN);
  footer("Quelques secondes");
  plat::present(lcd);
}

static void splash() {
  lcd.fillScreen(C_BG);
  for (int y = 6; y < H; y += 16) lcd.drawFastHLine(0, y, W, 0x061810u);
  padlock(W / 2, 30, C_GREEN);
  text("CYD//VAULT", W / 2, 98, F_XL, textdatum_t::middle_center, C_GREEN);
  lcd.fillRect(70, 122, 180, 2, C_GREEN);
  text("EDITION CARDPUTER ZERO", W / 2, 136, F_S, textdatum_t::middle_center, C_CYAN);
  char v[24];
  snprintf(v, sizeof(v), "v%s", VERSION);
  footer("[AES-256-GCM] + [ARGON2ID]");
  text(v, W - 4, H - 7, F_S, textdatum_t::middle_right, C_MUTED);
  plat::present(lcd);
}

// ---------------------------------------------------------------- Clavier
// Touche suivante. 0 = delai ecoule, -1 = verrouillage automatique
static int getKey(int timeoutMs = -1) {
  plat::present(lcd);
  uint32_t start = msNow();
  for (;;) {
    int slice = 1000;
    if (timeoutMs >= 0) {
      int left = timeoutMs - (int)(msNow() - start);
      if (left <= 0) return 0;
      slice = min(slice, left);
    }
    int k = plat::readKey(slice);
    if (k < 0 || plat::stopRequested()) quit();
    uint32_t now = msNow();
    if (k > 0) {
      lastKey = now;
      if (screenOff) {  // la touche ne fait que rallumer l'ecran
        screenOff = false;
        plat::backlight(true);
        continue;
      }
      return k;
    }
    uint32_t idle = now - lastKey;
    if (unlocked && idle >= AUTOLOCK_MS) {
      lockVault();
      return -1;
    }
    if (!unlocked && !screenOff && idle >= SCREEN_OFF_MS) {
      screenOff = true;
      plat::backlight(false);
    }
  }
}

// Fleches : Fn + F/Z/X/C (traduites par le noyau)
static int nav(int k) { return k; }

static void message(const char* head, const char* msg) {
  title(head);
  box("SYSTEME", msg, C_CYAN);
  footer("[ENT] OK");
  for (;;) {
    int k = nav(getKey());
    if (k < 0 || k == K_ENTER || k == K_ESC || k == ' ') return;
  }
}

static bool confirmBox(const char* head, const char* msg) {
  title(head);
  box("CONFIRMATION", msg, C_RED);
  footer("[O] oui    [N] non");
  for (;;) {
    int k = nav(getKey());
    if (k == 'o' || k == 'O' || k == 'y' || k == 'Y') return true;
    if (k < 0 || k == 'n' || k == 'N' || k == K_ESC) return false;
  }
}

// 1 = choix a, 2 = choix b, 0 = annulation
static int choiceBox(const char* head, const char* msg, const char* a, const char* b) {
  int sel = 0;  // 0 = a, 1 = b
  for (;;) {
    title(head);
    box("CHOIX", msg, C_CYAN);
    for (int i = 0; i < 2; i++) {  // deux boutons sous le message
      const char* l = i ? b : a;
      int x = i ? W / 2 + 4 : 8, w = W / 2 - 12;
      bool on = sel == i;
      if (on) frame(x, 134, w, 18, C_GREEN, C_GREEN_DIM);
      text(l, x + w / 2, 143, F_S, textdatum_t::middle_center, on ? C_GREEN : C_MUTED, on ? C_GREEN_DIM : C_BG);
    }
    footer("[Fn+Z/C] choisir  [ENT] valider  [ESC] annuler");
    int k = nav(getKey());
    if (k < 0 || k == K_ESC) return 0;
    if (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN || k == K_TAB) sel ^= 1;
    if (k == K_ENTER) return sel + 1;
  }
}

// Liste a parcourir. Renvoie l'indice choisi, -1 = retour, -2 = verrouillage
struct MenuItem {
  const char* label;
  const char* tag;
  uint32_t color;
};

static void menuRow(int y, int rh, const char* label, const char* tag, uint32_t color, bool sel) {
  if (sel) frame(2, y + 1, W - 4, rh - 2, color, C_GREEN_DIM);
  uint32_t bg = sel ? C_GREEN_DIM : C_BG;
  int tagW = tag && tag[0] ? textW(tag, F_S) + 8 : 0;
  char l[48];
  snprintf(l, sizeof(l), "%s%s", sel ? "> " : "  ", label);
  text(l, 8, y + rh / 2, fit(l, W - 20 - tagW, F_M), textdatum_t::middle_left, sel ? color : C_TEXT, bg);
  if (tagW) text(tag, W - 8, y + rh / 2, F_S, textdatum_t::middle_right, sel ? C_TEXT : C_MUTED, bg);
  wipe(l, sizeof(l));
}

static int menu(const char* head, const MenuItem* it, int n, int& sel, const char* hint) {
  // Fleches haut/bas (Fn + F / X), Entree ou fleche droite pour ouvrir, Esc pour revenir
  constexpr int RH = 22, Y0 = HDR + 3, ROWS = 6;
  int top = 0;
  for (;;) {
    sel = constrain(sel, 0, n - 1);
    if (sel < top) top = sel;
    if (sel >= top + ROWS) top = sel - ROWS + 1;
    title(head);
    for (int i = 0; i < ROWS && top + i < n; i++)
      menuRow(Y0 + i * RH, RH, it[top + i].label, it[top + i].tag, it[top + i].color, top + i == sel);
    if (n > ROWS) {  // ascenseur
      int bh = (ROWS * RH) * ROWS / n;
      int by = Y0 + (ROWS * RH - bh) * top / (n - ROWS);
      lcd.fillRect(W - 2, by, 2, bh, C_MUTED);
    }
    footer(hint);
    int k = nav(getKey());
    if (k < 0) return -2;
    if (k == K_ESC || k == K_BS) return -1;
    if (k == K_UP) sel = (sel + n - 1) % n;
    if (k == K_DOWN) sel = (sel + 1) % n;
    if (k == K_ENTER || k == K_RIGHT) return sel;
  }
}

// Saisie au clavier physique. false = annulation ou verrouillage
static bool input(const char* head, char* out, size_t size, bool secret, size_t minLen,
                  const char* help = nullptr) {
  wipe(out, size);
  size_t len = 0;
  bool show = false;
  char warn[40] = "";
  for (;;) {
    title(head);
    if (help) text(help, 6, 30, fit(help, W - 12, F_S), textdatum_t::middle_left, C_MUTED);
    // Champ : derniers caracteres, masques sauf le dernier (pour verifier la frappe)
    constexpr size_t SHOW = 20;
    char shown[SHOW + 1];
    size_t start = len > SHOW ? len - SHOW : 0, n = len - start;
    for (size_t i = 0; i < n; i++) shown[i] = (secret && !show && start + i + 1 < len) ? '*' : out[start + i];
    shown[n] = 0;
    frame(4, 44, W - 8, 40, C_GREEN, 0x07120Eu);
    lcd.setFont(F_MONO);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.setTextColor(C_TEXT, 0x07120Eu);
    lcd.drawString(shown, 14, 64);
    if (n < SHOW) lcd.fillRect(14 + (int)n * 14, 72, 12, 3, C_GREEN);  // curseur
    wipe(shown, sizeof(shown));
    char cnt[32];
    snprintf(cnt, sizeof(cnt), "%u car.%s", (unsigned)len, start ? "  (debut masque)" : "");
    text(cnt, W - 8, 94, F_S, textdatum_t::middle_right, C_MUTED);
    if (warn[0]) text(warn, W / 2, 118, F_M, textdatum_t::middle_center, C_AMBER);
    else if (secret) text("Saisie masquee", 8, 94, F_S, textdatum_t::middle_left, C_MUTED);
    footer(secret ? "[ENT] valider  [ESC] annuler  [TAB] voir" : "[ENT] valider  [ESC] annuler");
    int k = getKey();
    if (k < 0 || k == K_ESC) break;
    warn[0] = 0;
    if (k == K_ENTER) {
      if (len >= minLen) return true;
      snprintf(warn, sizeof(warn), "Minimum %u caracteres", (unsigned)minLen);
    } else if (k == K_BS || k == K_DEL) {
      if (len) out[--len] = 0;
    } else if (k == K_TAB) {
      show = secret && !show;
    } else if (k >= 32 && k < 127 && len + 1 < size) {
      out[len++] = (char)k;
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

static bool readExact(const char* path, uint8_t* buf, size_t len) {
  FILE* f = fopen(path, "rb");
  if (!f) return false;
  bool ok = fread(buf, 1, len, f) == len && fgetc(f) == EOF;
  fclose(f);
  return ok;
}

// Ecriture atomique : fichier temporaire puis renommage
static bool writeVault(const uint8_t* buf) {
  return writeVerified(TMP_PATH.c_str(), buf, V2_FILE_SIZE) &&
         rename(TMP_PATH.c_str(), VAULT_PATH.c_str()) == 0;
}

static bool commit() {
  if (!unlocked) return false;  // ne jamais ecrire un coffre efface
  uint8_t iv[12];
  randombytes_buf(iv, sizeof(iv));
  if (v2Seal(vault, vKey, vKdf, iv, fileBuf) && writeVault(fileBuf)) return true;
  message("ERREUR", "Echec d'ecriture : modification annulee");
  lockVault();
  return false;
}

// Support de sauvegarde : cle USB, carte montee, ou repertoire interne
static bool pickMedia(const char* head, char* dir, size_t n) {
  plat::Media m[8];
  int count = plat::listMedia(m, 8);
  if (count == 1) {
    if (!confirmBox(head, "Aucune cle USB : utiliser la memoire interne ?")) return false;
    strlcpy(dir, m[0].path, n);
    return true;
  }
  MenuItem it[8];
  for (int i = 0; i < count; i++) it[i] = {m[i].label, nullptr, C_GREEN};
  int sel = 0;
  int r = menu(head, it, count, sel, "[ENT] choisir  [ESC] annuler");
  if (r < 0) { plat::releaseMedia(); return false; }
  strlcpy(dir, m[r].path, n);
  return true;
}

static void backupMedia() {
  if (!readExact(VAULT_PATH.c_str(), fileBuf, V2_FILE_SIZE)) { message("ERREUR", "Coffre illisible"); return; }
  char dir[160];
  if (!pickMedia("SAUVEGARDE", dir, sizeof(dir))) return;
  std::string path = std::string(dir) + "/" + BACKUP_NAME, old = std::string(dir) + "/" + BACKUP_OLD;
  bool ok = true;
  if (fileExists(path.c_str())) {
    if (fileExists(old.c_str())) remove(old.c_str());
    ok = rename(path.c_str(), old.c_str()) == 0;
  }
  ok = ok && writeVerified(path.c_str(), fileBuf, V2_FILE_SIZE);
  plat::releaseMedia();
  message("Sauvegarde", ok ? "Sauvegarde chiffree : cydv2.bin. Cle retirable." : "Echec de la sauvegarde");
}

static void restoreMedia() {
  char dir[160];
  if (!pickMedia("RESTAURATION", dir, sizeof(dir))) return;
  std::string path = std::string(dir) + "/" + BACKUP_NAME;
  bool ok = readExact(path.c_str(), fileBuf, V2_FILE_SIZE);
  plat::releaseMedia();
  if (!ok) { message("Restauration", "cydv2.bin absent ou invalide"); return; }

  char master[V2_MASTER];
  if (!input("MdP de la sauvegarde", master, sizeof(master), true, 1)) return;
  busy("VERIFICATION");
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
  ok = writeVault(fileBuf);
  lockVault();
  message("Restauration", ok ? "OK. Deverrouillez le coffre." : "Echec : coffre inchange");
}

// ---------------------------------------------------------------- Cle maitre
// Argon2id regle pour environ 3 s de calcul sur cette carte, 16 Mio de memoire
static bool newKdf(KdfParams& p) {
  static const uint32_t MEMS[] = {ARGON_MEM_CZ, ARGON_MEM_CZ / 2, ARGON_MEM_KIB};
  randombytes_buf(p.salt, sizeof(p.salt));
  uint8_t k[32];
  for (uint32_t mem : MEMS) {
    KdfParams t = p;
    t.memKiB = mem;
    t.ops = 1;
    uint32_t t0 = msNow();
    bool ok = v2Derive("etalonnage", t, k);
    uint32_t dt = max<uint32_t>(1, msNow() - t0);
    wipe(k, sizeof(k));
    if (!ok) continue;
    t.ops = constrain(3000 / dt, ARGON_OPS_MIN, 32u);
    p = t;
    return true;
  }
  return false;
}

static bool sealNew(const char* master) {
  KdfParams p;
  if (!newKdf(p) || !v2Derive(master, p, vKey)) return false;
  vKdf = p;
  unlocked = true;
  return commit();
}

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
  char dir[160];
  if (!pickMedia("IMPORT CYD", dir, sizeof(dir))) return;
  std::string path = std::string(dir) + "/" + V1_NAME;
  bool ok = readExact(path.c_str(), fileBuf, VAULT_FILE_SIZE);
  plat::releaseMedia();
  if (!ok) { message("Import CYD", "cydvault.bin absent ou invalide"); return; }

  char master[V2_MASTER];
  if (!input("MdP du coffre CYD", master, sizeof(master), true, 1)) return;
  busy("VERIFICATION");
  uint8_t key[32], salt[16];
  uint32_t iter;
  ok = vaultOpen(fileBuf, VAULT_FILE_SIZE, master, v1Tmp, key, salt, iter);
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
  busy("CHIFFREMENT");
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
  if (!input("Nouveau MdP maitre", master, size, true, MIN_MASTER, "10 caracteres minimum")) return false;
  if (!input("Confirmez", again, sizeof(again), true, MIN_MASTER, "Retapez le meme mot de passe")) {
    wipe(master, size);
    return false;
  }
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
  busy("CREATION");
  lockVault();
  memset(&vault, 0, sizeof(vault));
  bool ok = sealNew(master);
  wipe(master, sizeof(master));
  if (!ok) {
    lockVault();
    message("ERREUR", "Creation impossible");
  }
}

static void unlockVault() {
  char master[V2_MASTER];
  if (!input("Mot de passe maitre", master, sizeof(master), true, 1)) return;
  // Delai croissant a partir de 3 echecs, conserve apres redemarrage
  if (fails >= 3) {
    uint32_t wait = min<uint32_t>(300, 5u << min<uint32_t>(fails - 3, 6));
    for (; wait; wait--) {
      title("ACCES BLOQUE");
      box("ANTI-FORCE BRUTE", "Trop d'essais : patientez", C_RED);
      char s[16];
      snprintf(s, sizeof(s), "%u s", (unsigned)wait);
      text(s, W / 2, 112, F_L, textdatum_t::middle_center, C_RED, 0x07120Eu);
      footer("");
      plat::present(lcd);
      if (plat::readKey(1000) < 0 || plat::stopRequested()) { wipe(master, sizeof(master)); quit(); }
    }
    lastKey = msNow();
  }
  fails++;
  saveConf();  // compte avant l'essai
  busy("DECHIFFREMENT");
  bool ok = readExact(VAULT_PATH.c_str(), fileBuf, V2_FILE_SIZE) &&
            v2Open(fileBuf, V2_FILE_SIZE, master, vault, vKey, vKdf);
  wipe(master, sizeof(master));
  lastKey = msNow();
  if (ok) {
    unlocked = true;
    fails = 0;
    saveConf();
  } else {
    wipe(&vault, sizeof(vault));
    message("Refuse", "Mot de passe faux ou coffre altere");
  }
}

static void changeMaster() {
  char master[V2_MASTER];
  if (!input("MdP maitre actuel", master, sizeof(master), true, 1)) return;
  busy("VERIFICATION");
  uint8_t key[32];
  bool ok = v2Derive(master, vKdf, key) && sodium_memcmp(key, vKey, 32) == 0;
  wipe(master, sizeof(master));
  wipe(key, sizeof(key));
  if (!ok) { message("Refuse", "Mot de passe actuel faux"); return; }
  if (!newMaster(master, sizeof(master)) || !unlocked) { wipe(master, sizeof(master)); return; }
  busy("CHIFFREMENT");
  ok = sealNew(master);
  wipe(master, sizeof(master));
  if (!ok) { lockVault(); return; }
  message("OK", "Refaites une sauvegarde");
}

// ---------------------------------------------------------------- Generateur
static uint32_t randBelow(uint32_t n) { return randombytes_uniform(n); }  // sans biais

static const char* SETS[4] = {"abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
                              "0123456789", "!@#$%^&*()-_=+[]{};:,.?"};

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
      uint32_t k = randBelow((uint32_t)n);
      out[i] = pool[k];
      seen |= cls[k];
    }
  } while (seen != mask);
  out[len] = 0;
  return n;
}

extern "C" const char cydv_words_start[];
extern "C" const char cydv_words_end[];
constexpr uint32_t WORD_COUNT = 7776;

static size_t nthWord(uint32_t k, char* out, size_t mx) {
  const char* p = cydv_words_start;
  for (uint32_t i = 0; i < k && p < cydv_words_end; p++)
    if (*p == '\n') i++;
  size_t n = 0;
  while (p < cydv_words_end && *p != '\n' && *p != '\r' && *p && n + 1 < mx) out[n++] = *p++;
  out[n] = 0;
  return n;
}

static const char* SEPS[4] = {"-", ".", "_", " "};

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

// Option du generateur : "1 a-z" allumee (cyan) ou eteinte (gris)
static int option(int x, int y, const char* key, const char* label, bool on) {
  text(key, x, y, F_S, textdatum_t::middle_left, C_CYAN);
  x += textW(key, F_S) + 3;
  if (on) {
    int w = textW(label, F_S) + 6;
    lcd.fillRect(x - 3, y - 7, w, 14, C_GREEN_DIM);
    text(label, x, y, F_S, textdatum_t::middle_left, C_GREEN, C_GREEN_DIM);
    return x + w + 6;
  }
  text(label, x, y, F_S, textdatum_t::middle_left, C_MUTED);
  return x + textW(label, F_S) + 9;
}

// replace >= 0 : nouveau mot de passe pour cette entree
static void generatorScreen(int replace = -1) {
  static bool phrase = false;
  static int len = 20, words = 6, sep = 0;
  static uint8_t mask = 0x0F;
  static bool noAmbiguous = true, caps = true, digit = true;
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
  while (unlocked) {
    title(replace >= 0 ? "NOUVEAU MOT DE PASSE" : "GENERATEUR");
    // Onglets et jauge de robustesse (pleine a 128 bits)
    int x = 4;
    for (int t = 0; t < 2; t++) {
      const char* l = t ? "PHRASE" : "CARACTERES";
      bool on = phrase == (t == 1);
      int w = textW(l, F_S) + 10;
      if (on) frame(x, 21, w, 15, C_CYAN, C_GREEN_DIM);
      text(l, x + 5, 29, F_S, textdatum_t::middle_left, on ? C_CYAN : C_MUTED, on ? C_GREEN_DIM : C_BG);
      x += w + 4;
    }
    uint32_t gc = bits < 60 ? C_RED : bits < 90 ? C_AMBER : C_GREEN;
    int gx = 176, gw = 70;
    lcd.drawRect(gx, 24, gw, 9, C_MUTED);
    lcd.fillRect(gx + 1, 25, (gw - 2) * min(bits, 128) / 128, 7, gc);
    char b[16];
    snprintf(b, sizeof(b), "%d bits", bits);
    text(b, W - 4, 29, F_S, textdatum_t::middle_right, gc);

    frame(2, 39, W - 4, 82, C_GREEN, 0x07120Eu);
    groupedPwd(pwd, 9, 43, W - 18, phrase, pwdFont(pwd, W - 18, 4));

    char v[24];
    if (phrase) {
      snprintf(v, sizeof(v), "%d mots", words);
      text(v, 6, 131, F_M, textdatum_t::middle_left, C_TEXT);
      char s[16];
      snprintf(s, sizeof(s), "sep. %s", sep == 3 ? "espace" : SEPS[sep]);
      int ox = 92;
      ox = option(ox, 131, "1", s, true);
      ox = option(92, 146, "2", "Majuscules", caps);
      option(ox, 146, "3", "un chiffre", digit);
    } else {
      snprintf(v, sizeof(v), "%d car.", len);
      text(v, 6, 131, F_M, textdatum_t::middle_left, C_TEXT);
      const char* L[4] = {"a-z", "A-Z", "0-9", "#$&"};
      int ox = 92;
      for (int s = 0; s < 4; s++) {
        char k[2] = {(char)('1' + s), 0};
        ox = option(ox, 131, k, L[s], mask & (1 << s));
      }
      option(92, 146, "5", "sans O0 Il1", noAmbiguous);
    }
    footer(replace >= 0 ? "[<>] long. [TAB] mode [ESP] autre [ENT] remplacer"
                        : "[<>] long. [TAB] mode [ESP] autre [ENT] garder");
    int k = nav(getKey());
    if (k < 0 || k == K_ESC) break;
    bool re = false;
    if (k == K_ENTER) {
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
    if (k == K_TAB) { phrase = !phrase; re = true; }
    int step = k == K_LEFT ? -1 : k == K_RIGHT ? 1 : k == K_DOWN ? -4 : k == K_UP ? 4 : 0;
    if (step) {
      if (phrase) words = constrain(words + (step > 0 ? 1 : -1), 4, 8);
      else len = constrain(len + step, 8, 64);
      re = true;
    }
    if (k == ' ' || k == 'n' || k == 'N') re = true;
    if (phrase) {
      if (k == '1') { sep = (sep + 1) % 4; re = true; }
      if (k == '2') { caps = !caps; re = true; }
      if (k == '3') { digit = !digit; re = true; }
    } else {
      if (k >= '1' && k <= '4') {
        uint8_t m = mask ^ (1 << (k - '1'));
        if (m) { mask = m; re = true; }
      }
      if (k == '5') { noAmbiguous = !noAmbiguous; re = true; }
    }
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
  bool ok = input("Nom du site", e.name, sizeof(e.name), false, 1, "Exemple : impots, banque, laposte") &&
            input("Identifiant (option)", e.user, sizeof(e.user), false, 0, "Adresse mail ou numero ; vide possible");
  if (ok) {
    if (password) strlcpy(e.pwd, password, sizeof(e.pwd));
    else ok = input("Mot de passe", e.pwd, sizeof(e.pwd), false, 1);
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
  if (!input("Cle 2FA (Base32)", b32, sizeof(b32), false, 16, "Lettres A-Z et chiffres 2-7, espaces ignores"))
    return false;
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
  while (unlocked && index < vault.count) {
    Item& e = vault.e[index];
    title(e.name);
    text("IDENTIFIANT", 6, 27, F_S, textdatum_t::middle_left, C_MUTED);
    text(e.user[0] ? e.user : "-", 6, 43, fit(e.user, W - 12, F_M), textdatum_t::middle_left);
    text("MOT DE PASSE", 6, 62, F_S, textdatum_t::middle_left, C_MUTED);
    if (e.totpLen) text("2FA", W - 6, 62, F_S, textdatum_t::middle_right, C_CYAN);
    if (visible) {
      bool ph = strlen(e.pwd) > 24 && strpbrk(e.pwd, "-._ ");
      groupedPwd(e.pwd, 6, 70, W - 12, ph, pwdFont(e.pwd, W - 12, 3));
    } else {
      text("**** **** ****", 6, 82, F_MONO, textdatum_t::middle_left, C_MUTED);
    }
    char d1[24], age[16], info[64];
    formatAge(e.changed, age, sizeof(age));
    if (e.changed) {
      formatDate(e.changed, d1, sizeof(d1));
      snprintf(info, sizeof(info), "Mot de passe du %s (%s)", d1, age);
    } else {
      strlcpy(info, "Date du mot de passe inconnue", sizeof(info));
    }
    bool old = isOld(e);
    text(info, 6, 145, F_S, textdatum_t::middle_left, old ? C_AMBER : C_MUTED);
    if (old) text("A CHANGER", W - 6, 145, F_S, textdatum_t::middle_right, C_AMBER);
    footer(visible ? "[V] cacher [2] 2FA [U] USB [C] changer [S] suppr."
                   : "[V] voir [2] 2FA [U] USB [C] changer [S] suppr.");
    int k = nav(getKey());
    if (k < 0 || k == K_ESC || k == K_BS || k == K_LEFT) return;
    k = tolower(k);
    if (k == 'v' || k == K_ENTER) visible = !visible;
    else if (k == 'u') usbScreen(index);
    else if (k == '2') {
      if (vault.e[index].totpLen) totpScreen(index);
      else addTotp(vault.e[index]);
    } else if (k == 'c') {
      int c = choiceBox("Changer le mot de passe", "Nouveau mot de passe :", "generer", "saisir");
      if (c == 1) generatorScreen(index);
      if (c == 2) {
        char pwd[V2_PWD];
        if (input("Nouveau mot de passe", pwd, sizeof(pwd), false, 1) && unlocked) {
          strlcpy(vault.e[index].pwd, pwd, sizeof(vault.e[index].pwd));
          vault.e[index].changed = nowStamp();
          commit();
        }
        wipe(pwd, sizeof(pwd));
      }
    } else if (k == 's' || k == K_DEL) {
      if (confirmBox("Supprimer ?", "Suppression definitive de l'entree") && unlocked) {
        for (int i = index; i < vault.count - 1; i++) vault.e[i] = vault.e[i + 1];
        wipe(&vault.e[--vault.count], sizeof(Item));
        commit();
        return;
      }
    }
  }
}

// ---------------------------------------------------------------- Saisie USB
// La carte se presente comme un clavier USB et tape dans le champ actif du PC (AZERTY francais)
static int32_t currentCode(const Item& e) {
  return totpCode(e.totp, e.totpLen, (uint64_t)time(nullptr) / e.period, e.digits);
}

static bool hidTap(uint8_t mod, uint8_t key) { return plat::hidReport(mod, key) && plat::hidReport(0, 0); }

static int usbType(const char* s, int& skipped) {
  int sent = 0;
  skipped = 0;
  for (; *s; s++) {
    KbStroke k;
    if (!azertyStroke(*s, k)) { skipped++; continue; }
    if (!hidTap(k.mod, k.key)) break;
    if (k.dead && !hidTap(0, KEY_SPACE)) break;  // touche morte suivie d'espace = caractere seul
    sent++;
  }
  return sent;
}

static void usbScreen(int index) {
  static bool enter = false;
  if (!plat::hidSupported()) {
    message("Saisie USB", "Mode clavier USB non installe (voir README)");
    return;
  }
  bool active = false;
  int sel = 0;
  while (unlocked && index < vault.count) {
    const Item& e = vault.e[index];
    bool hasUser = e.user[0] != 0;
    char head[48];
    snprintf(head, sizeof(head), "USB : %s", e.name);
    MenuItem it[5] = {{"MOT DE PASSE", nullptr, C_GREEN},
                      {"IDENTIFIANT", hasUser ? nullptr : "vide", hasUser ? C_GREEN : C_MUTED},
                      {"IDENTIFIANT+TAB+MDP", hasUser ? nullptr : "vide", hasUser ? C_GREEN : C_MUTED},
                      {"CODE 2FA", e.totpLen ? nullptr : "absent", e.totpLen ? C_GREEN : C_MUTED},
                      {"ENTREE A LA FIN", enter ? "OUI" : "NON", C_CYAN}};
    int r = menu(head, it, 5, sel, "Tape sur le PC (AZERTY)  [ENT] choisir");
    if (r < 0) break;
    if (r == 4) { enter = !enter; continue; }
    if ((r == 1 || r == 2) && !hasUser) continue;
    if (r == 3 && (!e.totpLen || !needClock())) continue;

    if (!active) {
      if (!confirmBox("Saisie USB", "La carte devient un clavier USB pour le PC")) continue;
      title("CONNEXION USB");
      box("USB", "Branchez la carte au PC (port USB-C de donnees)", C_CYAN);
      footer("Attente du PC : 15 s");
      plat::present(lcd);
      if (!plat::hidBegin(15000)) {
        plat::hidEnd();
        message("Saisie USB", "PC non detecte : cable ou port USB ?");
        continue;
      }
      active = true;
    }
    if (plat::hidCapsLock() &&
        !(confirmBox("Verr. Maj actif", "Desactivez Verr. Maj sur le PC, puis O") && !plat::hidCapsLock()))
      continue;

    // Compte a rebours : le temps de cliquer dans le bon champ du PC
    bool go = true;
    for (int sec = 3; sec > 0 && go; sec--) {
      title("SAISIE USB");
      text("Cliquez dans le champ du PC", W / 2, 34, F_M, textdatum_t::middle_center, C_CYAN);
      char n[4];
      snprintf(n, sizeof(n), "%d", sec);
      text(n, W / 2, 92, F_CODE, textdatum_t::middle_center, C_GREEN);
      footer("[ESC] annuler");
      uint32_t t0 = msNow();
      while (go && msNow() - t0 < 1000) {
        int k = nav(getKey(1000 - (int)(msNow() - t0)));
        if (k < 0 || k == K_ESC) go = false;
      }
    }
    if (!go || !unlocked) continue;
    const Item& f = vault.e[index];
    char buf[V2_USER + V2_PWD + 4];
    buf[0] = 0;
    if (r == 0) strlcpy(buf, f.pwd, sizeof(buf));
    if (r == 1) strlcpy(buf, f.user, sizeof(buf));
    if (r == 2) snprintf(buf, sizeof(buf), "%s\t%s", f.user, f.pwd);
    if (r == 3) snprintf(buf, sizeof(buf), "%0*ld", (int)constrain(f.digits, 6, 8), (long)(currentCode(f) % 100000000));
    int skipped = 0;
    int sent = usbType(buf, skipped);
    int len = (int)strlen(buf);
    wipe(buf, sizeof(buf));
    if (enter && sent + skipped == len) hidTap(0, KEY_ENTER);
    char msg[64];
    if (sent + skipped < len) snprintf(msg, sizeof(msg), "Interrompu : %d/%d caracteres", sent, len);
    else if (skipped) snprintf(msg, sizeof(msg), "%d envoye(s), %d impossible(s)", sent, skipped);
    else snprintf(msg, sizeof(msg), "%d caractere(s) envoye(s)", sent);
    message("Saisie USB", msg);
  }
  if (active) plat::hidEnd();  // le port USB reprend son role normal
}

// ---------------------------------------------------------------- Liste
static void listScreen() {
  constexpr int RH = 22, Y0 = HDR + 3, ROWS = 6;
  char filter[24] = "";
  int sel = 0, top = 0;
  static int idx[V2_MAX];
  while (unlocked) {
    int n = 0;
    for (int i = 0; i < vault.count; i++)
      if (!filter[0] || strcasestr(vault.e[i].name, filter) || strcasestr(vault.e[i].user, filter)) idx[n++] = i;
    sel = n ? constrain(sel, 0, n - 1) : 0;
    if (sel < top) top = sel;
    if (sel >= top + ROWS) top = sel - ROWS + 1;
    top = constrain(top, 0, max(0, n - ROWS));
    char head[48];
    if (filter[0]) snprintf(head, sizeof(head), "COFFRE  %d / %u", n, (unsigned)vault.count);
    else snprintf(head, sizeof(head), "COFFRE  %u / %d", (unsigned)vault.count, V2_MAX);
    title(head);
    if (!n) centered(vault.count ? "AUCUN RESULTAT" : "COFFRE VIDE", 80, F_L, C_MUTED);
    for (int i = 0; i < ROWS && top + i < n; i++) {
      const Item& e = vault.e[idx[top + i]];
      char tag[24], age[16];
      formatAge(e.changed, age, sizeof(age));
      snprintf(tag, sizeof(tag), "%s%s", e.totpLen ? "2FA " : "", age);
      menuRow(Y0 + i * RH, RH, e.name, tag, isOld(e) ? C_AMBER : C_GREEN, top + i == sel);
    }
    if (n > ROWS) {
      int bh = (ROWS * RH) * ROWS / n;
      int by = Y0 + (ROWS * RH - bh) * top / (n - ROWS);
      lcd.fillRect(W - 2, by, 2, bh, C_MUTED);
    }
    if (filter[0]) {
      char f[48];
      snprintf(f, sizeof(f), "[Recherche :] %s_   [ESC] effacer", filter);
      footer(f);
    } else {
      footer("Tapez pour chercher  [ENT] ouvrir [ESC]");
    }
    int k = getKey();
    if (k < 0) return;
    int m = nav(k);
    size_t fl = strlen(filter);
    if (m == K_ESC) {
      if (!fl) return;
      filter[0] = 0;
      sel = top = 0;
    } else if (m == K_BS || m == K_DEL) {
      if (fl) filter[fl - 1] = 0;
      else return;
    } else if (m == K_UP) {
      if (n) sel = (sel + n - 1) % n;
    } else if (m == K_DOWN) {
      if (n) sel = (sel + 1) % n;
    } else if (m == K_ENTER || m == K_RIGHT) {
      if (n) showEntry(idx[sel]);
    } else if (k > 32 && k < 127 && fl + 1 < sizeof(filter)) {
      filter[fl] = (char)k;
      filter[fl + 1] = 0;
      sel = top = 0;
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
  wipe(raw, sizeof(raw));
}

static bool needClock() {
  if (clockValid()) return true;
  message("Horloge", "Reglez la date et l'heure (REGLAGES)");
  return false;
}

static void countdown(int x, int y, int w, int remain, int period) {
  uint32_t c = remain <= 5 ? C_RED : C_CYAN;
  lcd.drawRect(x, y, w, 8, C_MUTED);
  lcd.fillRect(x + 1, y + 1, (w - 2) * remain / period, 6, c);
  char s[8];
  snprintf(s, sizeof(s), "%d s", remain);
  text(s, x + w + 6, y + 4, F_S, textdatum_t::middle_left, c);
}

static void totpScreen(int index) {
  if (!needClock()) return;
  while (unlocked && index < vault.count && vault.e[index].totpLen) {
    const Item& e = vault.e[index];
    int64_t now = time(nullptr);
    uint64_t counter = (uint64_t)now / e.period;
    char cur[16], nxt[16];
    formatCode(totpCode(e.totp, e.totpLen, counter, e.digits), e.digits, cur, sizeof(cur));
    formatCode(totpCode(e.totp, e.totpLen, counter + 1, e.digits), e.digits, nxt, sizeof(nxt));
    title(e.name);
    text("CODE 2FA", 6, 28, F_S, textdatum_t::middle_left, C_MUTED);
    text(cur, W / 2, 70, F_CODE, textdatum_t::middle_center, C_GREEN);
    char s[40];
    snprintf(s, sizeof(s), "Suivant : %s", nxt);
    text(s, W / 2, 112, F_M, textdatum_t::middle_center, C_MUTED);
    wipe(cur, sizeof(cur));
    wipe(nxt, sizeof(nxt));
    wipe(s, sizeof(s));
    int remain = (int)(e.period - now % e.period);
    countdown(60, 132, 170, remain, e.period);
    footer("[ESC] retour   [U] USB   [S] supprimer la 2FA");
    int k = nav(getKey(1000));
    if (k < 0 || k == K_ESC || k == K_BS || k == K_LEFT) return;
    k = tolower(k);
    if (k == 'u') usbScreen(index);
    if (k == 's' || k == K_DEL) {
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

// Tous les codes 2FA sur un ecran
static void codesScreen() {
  if (!needClock()) return;
  constexpr int RH = 26, Y0 = HDR + 14, ROWS = 4;
  int top = 0;
  while (unlocked) {
    static int idx[V2_MAX];
    int n = 0;
    for (int i = 0; i < vault.count; i++)
      if (vault.e[i].totpLen) idx[n++] = i;
    if (!n) { message("Codes 2FA", "Aucune entree avec 2FA (ouvrez une entree, touche 2)"); return; }
    top = constrain(top, 0, max(0, n - ROWS));
    int64_t now = time(nullptr);
    title("CODES 2FA");
    countdown(6, HDR + 3, 240, (int)(30 - now % 30), 30);
    for (int i = 0; i < ROWS && top + i < n; i++) {
      const Item& e = vault.e[idx[top + i]];
      int y = Y0 + i * RH;
      char code[16];
      formatCode(totpCode(e.totp, e.totpLen, (uint64_t)now / e.period, e.digits), e.digits, code, sizeof(code));
      text(e.name, 8, y + RH / 2, fit(e.name, 140, F_M), textdatum_t::middle_left, C_TEXT);
      text(code, W - 8, y + RH / 2, F_L, textdatum_t::middle_right, C_GREEN);
      lcd.drawFastHLine(4, y + RH - 1, W - 8, C_GRID);
      wipe(code, sizeof(code));
    }
    if (n > ROWS) {
      int bh = (ROWS * RH) * ROWS / n;
      int by = Y0 + (ROWS * RH - bh) * top / (n - ROWS);
      lcd.fillRect(W - 2, by, 2, bh, C_MUTED);
    }
    footer(n > ROWS ? "[ESC] retour   [haut/bas] defiler" : "[ESC] retour");
    int k = nav(getKey(1000));
    if (k < 0 || k == K_ESC || k == K_BS || k == K_LEFT) return;
    if (k == K_UP) top--;
    if (k == K_DOWN) top++;
  }
}

// ---------------------------------------------------------------- Reglages
// Saisie de l'heure locale (fuseau du systeme), convertie en UTC pour l'horloge et la RTC
static void clockScreen() {
  time_t t = clockValid() ? time(nullptr) : 1767225600;  // 01/01/2026 par defaut
  tm l;
  localtime_r(&t, &l);
  int v[5] = {l.tm_mday, l.tm_mon + 1, l.tm_year + 1900, l.tm_hour, l.tm_min};
  const char* NAMES[5] = {"JOUR", "MOIS", "ANNEE", "HEURE", "MIN."};
  int col = 0;
  for (;;) {
    title("DATE ET HEURE");
    for (int i = 0; i < 5; i++) {
      int cx = 8 + i * 61;
      bool s = i == col;
      text(NAMES[i], cx + 29, 32, F_S, textdatum_t::middle_center, s ? C_CYAN : C_MUTED);
      if (s) frame(cx, 42, 58, 44, C_CYAN, C_GREEN_DIM);
      char b[8];
      snprintf(b, sizeof(b), i == 2 ? "%04d" : "%02d", v[i]);
      text(b, cx + 29, 64, i == 2 ? F_M : F_L, textdatum_t::middle_center, s ? C_GREEN : C_TEXT,
           s ? C_GREEN_DIM : C_BG);
    }
    tzset();
    char z[64];
    snprintf(z, sizeof(z), "Fuseau du systeme : %s / %s", tzname[0], tzname[1]);
    text(z, W / 2, 104, F_S, textdatum_t::middle_center, C_MUTED);
    text("Heure d'ete selon le fuseau", W / 2, 120, F_S, textdatum_t::middle_center, C_MUTED);
    footer("[<>] champ  [haut/bas] regler  [ENT] valider");
    int k = nav(getKey());
    if (k < 0 || k == K_ESC) return;
    if (k == K_LEFT) col = (col + 4) % 5;
    if (k == K_RIGHT || k == K_TAB) col = (col + 1) % 5;
    int step = k == K_UP ? 1 : k == K_DOWN ? -1 : 0;
    if (step) {
      v[col] += step;
      v[1] = (v[1] + 11) % 12 + 1;
      v[2] = constrain(v[2], 2025, 2099);
      v[3] = (v[3] + 24) % 24;
      v[4] = (v[4] + 60) % 60;
      int dim = daysInMonth(v[2], v[1]);
      if (v[0] < 1) v[0] = dim;
      if (v[0] > dim) v[0] = col == 0 ? 1 : dim;
    }
    if (k == K_ENTER) {
      tm n = {};
      n.tm_mday = v[0];
      n.tm_mon = v[1] - 1;
      n.tm_year = v[2] - 1900;
      n.tm_hour = v[3];
      n.tm_min = v[4];
      n.tm_isdst = -1;
      time_t utc = mktime(&n);
      message("Horloge", plat::setClock((int64_t)utc) ? "Date et heure enregistrees"
                                                       : "Refuse : lancer le programme en root");
      return;
    }
  }
}

static void settingsScreen() {
  int sel = 0;
  while (unlocked) {
    MenuItem it[7] = {{"SAUVEGARDER", "cle USB", C_GREEN},
                      {"RESTAURER", "cle USB", C_GREEN},
                      {"IMPORTER COFFRE CYD", "v1", C_GREEN},
                      {"CHANGER MDP MAITRE", nullptr, C_GREEN},
                      {"DATE ET HEURE", clockValid() ? nullptr : "A REGLER", C_GREEN},
                      {"RADIOS AU DEMARRAGE", radioOff ? "COUPEES" : "LAISSEES", C_CYAN},
                      {"RETOUR", nullptr, C_CYAN}};
    char hint[64];
    snprintf(hint, sizeof(hint), "Argon2id %u passes, %u Mio", (unsigned)vKdf.ops, (unsigned)(vKdf.memKiB / 1024));
    int r = menu("REGLAGES", it, 7, sel, hint);
    if (r < 0 || r == 6) return;
    if (r == 0) backupMedia();
    if (r == 1) restoreMedia();
    if (r == 2) importV1();
    if (r == 3) changeMaster();
    if (r == 4) clockScreen();
    if (r == 5) {
      radioOff = !radioOff;
      saveConf();
      if (radioOff && plat::remoteSession())
        message("Radios", "Lance par SSH : coupure au prochain lancement sur la carte");
      else if (radioOff && !plat::blockRadios())
        message("Radios", "Refuse : lancer le programme en root");
    }
  }
}

static void homeScreen() {
  static int sel = 0;
  char count[24], codes[24];
  int n2fa = 0;
  for (int i = 0; i < vault.count; i++) n2fa += vault.e[i].totpLen ? 1 : 0;
  snprintf(count, sizeof(count), "%u / %d", (unsigned)vault.count, V2_MAX);
  snprintf(codes, sizeof(codes), "%d compte(s)", n2fa);
  MenuItem it[6] = {{"GENERER", "mdp ou phrase", C_GREEN}, {"COFFRE", count, C_GREEN},
                    {"CODES 2FA", codes, C_GREEN},        {"AJOUTER", "saisie", C_GREEN},
                    {"REGLAGES", "USB, heure", C_CYAN},   {"VERROUILLER", "efface", C_RED}};
  int r = menu("CYD//VAULT", it, 6, sel, "[Fn+F/X] choisir  [ENT] ouvrir");
  if (r == -1) return;
  if (r == 0) generatorScreen();
  if (r == 1) listScreen();
  if (r == 2) codesScreen();
  if (r == 3) addEntry(nullptr);
  if (r == 4) settingsScreen();
  if (r == 5) lockVault();
}

static void lockedScreen() {
  static int sel = 0;
  bool exists = fileExists(VAULT_PATH.c_str());
  const char* L[4] = {exists ? "DEVERROUILLER" : "CREER UN COFFRE", "RESTAURER", "IMPORTER CYD", "QUITTER"};
  for (;;) {
    title("CYD//VAULT");
    padlock(54, 52, C_GREEN);
    text("[ ACCES RESTREINT ]", 112, 32, F_S, textdatum_t::middle_left, C_CYAN);
    int rs = plat::radioState();
    text(rs == 0 ? "HORS LIGNE" : rs > 0 ? "WI-FI / BT ACTIFS" : "RADIOS : ?", 112, 48, F_S,
         textdatum_t::middle_left, rs == 0 ? C_GREEN : rs > 0 ? C_RED : C_AMBER);
    for (int i = 0; i < 4; i++) {
      int y = 62 + i * 21;
      bool on = i == sel;
      uint32_t c = i == 0 ? C_GREEN : i == 3 ? C_MUTED : C_TEXT;
      if (on) frame(108, y, W - 112, 20, C_GREEN, C_GREEN_DIM);
      text(on ? ">" : " ", 114, y + 10, F_M, textdatum_t::middle_left, C_GREEN, on ? C_GREEN_DIM : C_BG);
      text(L[i], 130, y + 10, fit(L[i], W - 140, F_M), textdatum_t::middle_left, on ? C_GREEN : c,
           on ? C_GREEN_DIM : C_BG);
    }
    footer("[Fn+F/X] choisir  [ENT] valider");
    int k = nav(getKey());
    if (k < 0) return;
    if (k == K_UP) sel = (sel + 3) % 4;
    if (k == K_DOWN) sel = (sel + 1) % 4;
    if (k != K_ENTER && k != K_RIGHT) continue;
    if (sel == 0) exists ? unlockVault() : createVault();
    else if (sel == 1) restoreMedia();
    else if (sel == 2) importV1();
    else if (confirmBox("Quitter", "Fermer CYD Vault ?")) quit();
    return;
  }
}

// ---------------------------------------------------------------- Demarrage
// Pas de fichier d'echange ni de vidage memoire : les secrets restent en RAM
static void hardenProcess() {
  rlimit rl = {0, 0};
  setrlimit(RLIMIT_CORE, &rl);
  prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
  // Hors root, la limite de memoire verrouillable (8 Mio en general) empecherait Argon2id
  // d'obtenir ses 16 Mio : verrouillage seulement en root
  if (geteuid() != 0 || mlockall(MCL_CURRENT | MCL_FUTURE) != 0)
    fprintf(stderr, "cyd-vault : memoire non verrouillee (lancer en root pour l'eviter)\n");
  umask(077);
}

int main(int argc, char** argv) {
  for (int i = 1; i < argc; i++)
    if (!strcmp(argv[i], "--version")) { printf("cyd-vault %s\n", VERSION); return 0; }
  hardenProcess();
  if (sodium_init() < 0) return 1;
  if (!plat::init(argc, argv)) return 1;
  std::string dir = plat::dataDir();
  VAULT_PATH = dir + "/vault2.bin";
  TMP_PATH = dir + "/vault2.tmp";
  CONF_PATH = dir + "/settings.conf";
  loadConf();
  // Par SSH, couper le Wi-Fi couperait la connexion : radios laissees (signalees en rouge)
  if (radioOff && !plat::remoteSession()) plat::blockRadios();

  lcd.setColorDepth(16);
  if (!lcd.createSprite(W, H)) { plat::shutdown(); return 1; }
  splash();
  plat::readKey(1200);
  lastKey = msNow();
  for (;;) {
    if (unlocked) homeScreen();
    else lockedScreen();
  }
}
