// Generateur de mots de passe + coffre-fort chiffre pour NM-CYD-C5 (ESP32-C5)
// Aucun WiFi ni Bluetooth : le coffre reste hors ligne.
#include <algorithm>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <bootloader_random.h>
#include <driver/gpio.h>
#include <driver/sdspi_host.h>
#include <driver/spi_master.h>
#include <esp_littlefs.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <sdmmc_cmd.h>
#include "lgfx_cyd.h"
#include "vault_crypto.h"

using std::max;
using std::min;
#define constrain(a, lo, hi) ((a) < (lo) ? (lo) : ((a) > (hi) ? (hi) : (a)))

static uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }
static void delay(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

static const char* VAULT_PATH = "/lfs/vault.bin";
static const char* TMP_PATH = "/lfs/vault.tmp";
static const char* SD_PATH = "/sd/cydvault.bin";
static const char* SD_OLD = "/sd/cydvault.old";
constexpr uint32_t AUTOLOCK_MS = 120000;  // verrouillage apres 2 min sans toucher
constexpr size_t MIN_MASTER = 10;

LGFX lcd;
static nvs_handle_t prefs;
static sdmmc_card_t* sdCard = nullptr;

static VaultData vault;
static VaultData restoreTmp;
static uint8_t fileBuf[VAULT_FILE_SIZE];
static uint8_t vKey[32];
static uint8_t vSalt[16];
static uint32_t vIter = KDF_ITER;
static bool unlocked = false;

// ---------------------------------------------------------------- Securite
static void wipe(void* p, size_t n) { mbedtls_platform_zeroize(p, n); }

static void forgetBtns();

static void lockVault() {
  forgetBtns();  // les libelles peuvent contenir des noms de sites
  wipe(&vault, sizeof(vault));
  wipe(vKey, sizeof(vKey));
  unlocked = false;
}

// ---------------------------------------------------------------- Theme
// Couleurs RGB565 : toujours en uint16_t (un int serait lu comme du RGB888)
constexpr uint16_t C_BG = 0x0021;         // #04070A fond
constexpr uint16_t C_GRID = 0x09E5;       // #0B3D2E quadrillage
constexpr uint16_t C_MUTED = 0x1BCB;      // #1F7A5A texte discret
constexpr uint16_t C_GREEN = 0x07F3;      // #00FF9C action
constexpr uint16_t C_GREEN_DIM = 0x01E4;  // #003D27 bouton actif
constexpr uint16_t C_CYAN = 0x073F;       // #00E5FF navigation / info
constexpr uint16_t C_RED = 0xF96C;        // #FF2E63 danger
constexpr uint16_t C_AMBER = 0xFD80;      // #FFB000 avertissement
constexpr uint16_t C_TEXT = 0xCFFD;       // #C8FFE8 texte courant

enum Tone : uint8_t { T_GO, T_NAV, T_DANGER, T_ON, T_OFF };

// ---------------------------------------------------------------- Polices
// Polices vectorielles (DejaVu) a la place de la police 6x8 agrandie
static const lgfx::IFont* const FONTS[4] = {&fonts::DejaVu9, &fonts::DejaVu12, &fonts::DejaVu18,
                                            &fonts::DejaVu24};
enum FontSize : uint8_t { F_TINY, F_SMALL, F_BIG, F_HUGE };

static void useFont(int size) {
  lcd.setFont(FONTS[size]);
  lcd.setTextSize(1);
}

// Plus grande police (jusqu'a 'size') dans laquelle le texte tient en largeur
static void fitFont(const char* s, int maxW, int size = F_BIG) {
  for (; size > F_TINY; size--) {
    useFont(size);
    if (lcd.textWidth(s) <= maxW) return;
  }
  useFont(F_TINY);
}

// Texte a chasse fixe (mots de passe, saisie) : un caractere par case
constexpr int CELL = 14;   // FreeMonoBold12pt7b avance de 14 px
constexpr int COLS = 22;   // 22 x 14 = 308 px
constexpr int ROW_H = 20;

// ---------------------------------------------------------------- Interface
struct Btn {
  int x, y, w, h;
  bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

// Boutons affiches, pour l'effet d'appui
struct Drawn {
  Btn b;
  Tone t;
  bool menu;
  uint8_t size;  // police maximale
  char label[28];
  char tag[8];
};
static Drawn drawn[48];
static int drawnCount = 0;

static void forgetBtns() {
  wipe(drawn, sizeof(drawn));
  drawnCount = 0;
}

// Cadre a coins coupes (haut-gauche et bas-droite)
static void frame(int x, int y, int w, int h, uint16_t line, uint16_t fill) {
  int c = min(6, min(w, h) / 5);
  int x1 = x + w - 1, y1 = y + h - 1;
  lcd.fillRect(x, y, w, h, fill);
  if (fill != C_BG) {
    lcd.fillTriangle(x, y, x + c, y, x, y + c, C_BG);
    lcd.fillTriangle(x1, y1, x1 - c, y1, x1, y1 - c, C_BG);
  }
  lcd.drawLine(x + c, y, x1, y, line);
  lcd.drawLine(x1, y, x1, y1 - c, line);
  lcd.drawLine(x1, y1 - c, x1 - c, y1, line);
  lcd.drawLine(x1 - c, y1, x, y1, line);
  lcd.drawLine(x, y1, x, y + c, line);
  lcd.drawLine(x, y + c, x + c, y, line);
}

static void renderBtn(const Drawn& d, bool pressed) {
  uint16_t line = C_GREEN, fill = C_BG, text = C_GREEN;
  switch (d.t) {
    case T_GO: break;
    case T_NAV: line = text = C_CYAN; break;
    case T_DANGER: line = text = C_RED; break;
    case T_ON: fill = C_GREEN_DIM; break;
    case T_OFF: line = text = C_MUTED; break;
  }
  if (pressed) {
    fill = line;
    text = C_BG;
  }
  const Btn& b = d.b;
  frame(b.x + 1, b.y + 1, b.w - 2, b.h - 2, line, fill);
  lcd.setTextColor(text, fill);
  if (d.menu) {
    useFont(F_TINY);
    int tagW = d.tag[0] ? lcd.textWidth(d.tag) + 8 : 0;
    fitFont(d.label, b.w - 24 - tagW, d.size);
    lcd.setTextColor(text, fill);
    lcd.setTextDatum(textdatum_t::middle_left);
    lcd.drawString(d.label, b.x + 12, b.y + b.h / 2 + 1);
    if (d.tag[0]) {
      useFont(F_TINY);
      lcd.setTextColor(pressed ? C_BG : C_MUTED, fill);
      lcd.setTextDatum(textdatum_t::middle_right);
      lcd.drawString(d.tag, b.x + b.w - 12, b.y + b.h / 2 + 1);
    }
  } else {
    fitFont(d.label, b.w - 8, d.size);
    lcd.setTextDatum(textdatum_t::middle_center);
    lcd.drawString(d.label, b.x + b.w / 2, b.y + b.h / 2 + 1);
  }
}

static void addBtn(const Btn& b, const char* label, Tone t, bool menu, const char* tag,
                   uint8_t size) {
  int i = 0;
  while (i < drawnCount && !(drawn[i].b.x == b.x && drawn[i].b.y == b.y &&
                             drawn[i].b.w == b.w && drawn[i].b.h == b.h))
    i++;
  if (i == drawnCount) {
    if (drawnCount < (int)(sizeof(drawn) / sizeof(drawn[0]))) drawnCount++;
    else i = drawnCount - 1;
  }
  Drawn& d = drawn[i];
  d.b = b;
  d.t = t;
  d.menu = menu;
  d.size = size;
  strlcpy(d.label, label, sizeof(d.label));
  strlcpy(d.tag, tag ? tag : "", sizeof(d.tag));
  renderBtn(d, false);
}

// size : police maximale, pour garder une rangee de boutons homogene
static void drawBtn(const Btn& b, const char* label, Tone t = T_GO, uint8_t size = F_BIG) {
  addBtn(b, label, t, false, nullptr, size);
}

// Entree de menu : "> LIBELLE" a gauche, etiquette discrete a droite
static void menuBtn(const Btn& b, const char* label, Tone t = T_GO, const char* tag = nullptr) {
  char l[28];
  snprintf(l, sizeof(l), "> %s", label);
  addBtn(b, l, t, true, tag, F_BIG);
  wipe(l, sizeof(l));
}

// Inverse brievement le bouton touche
static void flashBtn(int x, int y) {
  for (int i = drawnCount - 1; i >= 0; i--)
    if (drawn[i].b.hit(x, y)) {
      renderBtn(drawn[i], true);
      delay(70);
      renderBtn(drawn[i], false);
      return;
    }
}

// size : F_TINY a F_HUGE, reduite si le texte ne tient pas dans l'ecran
static void centered(const char* text, int y, int size = F_SMALL, uint16_t color = C_TEXT) {
  fitFont(text, 300, size);
  lcd.setTextColor(color, C_BG);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.drawString(text, 160, y);
}

// Bandeau : titre a gauche, etat du coffre a droite
static void header(const char* t, uint16_t color = C_CYAN) {
  lcd.fillRect(0, 0, 320, 24, C_BG);
  lcd.setTextDatum(textdatum_t::middle_left);
  fitFont(t, 264);
  lcd.setTextColor(color, C_BG);
  lcd.drawString(t, 6, 12);
  uint16_t c = unlocked ? C_GREEN : C_RED;
  lcd.fillCircle(278, 12, 3, c);
  useFont(F_TINY);
  lcd.setTextColor(c, C_BG);
  lcd.drawString(unlocked ? "OPEN" : "LOCK", 286, 12);
  lcd.drawFastHLine(0, 24, 320, C_CYAN);
  lcd.drawFastHLine(0, 25, 48, C_CYAN);
}

static void title(const char* t) {
  forgetBtns();
  lcd.fillScreen(C_BG);
  header(t);
}

static void footer(const char* left, const char* right) {
  lcd.drawFastHLine(0, 226, 320, C_GRID);
  useFont(F_TINY);
  lcd.setTextColor(C_MUTED, C_BG);
  lcd.setTextDatum(textdatum_t::middle_left);
  lcd.drawString(left, 6, 233);
  lcd.setTextDatum(textdatum_t::middle_right);
  lcd.drawString(right, 314, 233);
}

static void grid() {
  for (int x = 40; x < 320; x += 40) lcd.drawFastVLine(x, 26, 200, C_GRID);
  for (int y = 60; y < 226; y += 40) lcd.drawFastHLine(0, y, 320, C_GRID);
}

static void padlock(int cx, int cy) {
  lcd.fillArc(cx, cy - 8, 12, 16, 180, 360, C_CYAN);
  lcd.fillRect(cx - 16, cy - 8, 4, 8, C_CYAN);
  lcd.fillRect(cx + 12, cy - 8, 4, 8, C_CYAN);
  lcd.fillRect(cx - 24, cy, 48, 36, C_BG);
  lcd.drawRect(cx - 24, cy, 48, 36, C_GREEN);
  lcd.drawRect(cx - 23, cy + 1, 46, 34, C_GREEN);
  lcd.fillCircle(cx, cy + 14, 5, C_GREEN);
  lcd.fillRect(cx - 2, cy + 16, 4, 10, C_GREEN);
}

// Ecran d'attente pendant un calcul long (derivation de cle)
static void busy(const char* t) {
  title(t);
  char line[54];
  useFont(F_TINY);
  lcd.setTextDatum(textdatum_t::top_left);
  lcd.setTextColor(C_GRID, C_BG);
  for (int r = 0; r < 16; r++) {
    for (int i = 0; i < 52; i += 2) snprintf(line + i, 3, "%02X", (unsigned)(esp_random() & 0xFF));
    lcd.drawString(line, 4, 32 + r * 12);
  }
  frame(40, 100, 240, 40, C_GREEN, C_BG);
  lcd.fillRect(42, 102, 236, 36, C_BG);
  centered(t, 121, F_BIG, C_GREEN);
}

static void splash() {
  forgetBtns();
  lcd.fillScreen(C_BG);
  grid();
  lcd.fillRect(0, 86, 320, 70, C_BG);
  lcd.setFont(&fonts::Orbitron_Light_24);
  lcd.setTextSize(1);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.setTextColor(C_GREEN, C_BG);
  lcd.drawString("CYD VAULT", 160, 106);
  lcd.drawFastHLine(70, 126, 180, C_CYAN);
  centered("INITIALISATION...", 142, F_SMALL, C_CYAN);
  footer("AES-256-GCM", "HORS LIGNE");
}

// Mot de passe colore par famille de caracteres
static uint16_t charColor(char ch) {
  if (ch >= 'a' && ch <= 'z') return C_GREEN;
  if (ch >= 'A' && ch <= 'Z') return C_CYAN;
  if (ch >= '0' && ch <= '9') return C_TEXT;
  return C_RED;
}

// Texte long sur plusieurs lignes, un caractere par case.
// color == 0 : couleur par famille de caracteres (mots de passe)
static void wrapped(const char* s, int y, uint16_t color) {
  char ch[2] = {0, 0};
  lcd.setFont(&fonts::FreeMonoBold12pt7b);
  lcd.setTextSize(1);
  lcd.setTextDatum(textdatum_t::top_center);
  for (size_t i = 0; s[i]; i++) {
    ch[0] = s[i];
    lcd.setTextColor(color ? color : charColor(s[i]));
    lcd.drawString(ch, 10 + (i % COLS) * CELL + CELL / 2, y + (i / COLS) * ROW_H);
  }
  wipe(ch, sizeof(ch));
}

static void wrappedPwd(const char* s, int y) { wrapped(s, y, 0); }

// Attend un appui. false = verrouillage automatique (coffre deja efface)
static bool waitTap(int& x, int& y) {
  uint32_t start = millis();
  uint32_t released = millis();
  int32_t tx, ty;
  while (millis() - released < 60) {  // relachement stable (anti-rebond)
    if (lcd.getTouch(&tx, &ty)) released = millis();
    if (unlocked && millis() - start > AUTOLOCK_MS) { lockVault(); return false; }
    delay(5);
  }
  for (;;) {
    if (lcd.getTouch(&tx, &ty)) {
      delay(15);
      if (lcd.getTouch(&tx, &ty)) {
        x = tx;
        y = ty;
        flashBtn(x, y);
        return true;
      }
    }
    if (unlocked && millis() - start > AUTOLOCK_MS) { lockVault(); return false; }
    delay(10);
  }
}

// Panneau de texte encadre
static void panel(const char* tagline, const char* text, uint16_t line) {
  frame(16, 44, 288, 104, line, C_BG);
  useFont(F_TINY);
  lcd.fillRect(28, 38, lcd.textWidth(tagline) + 8, 12, C_BG);
  lcd.setTextColor(line, C_BG);
  lcd.setTextDatum(textdatum_t::middle_left);
  lcd.drawString(tagline, 32, 44);
  fitFont(text, 270);
  lcd.setTextColor(C_TEXT, C_BG);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.drawString(text, 160, 96);
}

static void message(const char* head, const char* text) {
  title(head);
  panel("SYSTEME", text, C_CYAN);
  Btn ok{100, 170, 120, 44};
  drawBtn(ok, "OK", T_ON);
  int x, y;
  while (waitTap(x, y))
    if (ok.hit(x, y)) return;
}

static bool confirmBox(const char* head, const char* text) {
  title(head);
  panel("CONFIRMATION", text, C_RED);
  Btn no{20, 170, 130, 44}, yes{170, 170, 130, 44};
  drawBtn(no, "NON", T_NAV);
  drawBtn(yes, "OUI", T_DANGER);
  int x, y;
  while (waitTap(x, y)) {
    if (no.hit(x, y)) return false;
    if (yes.hit(x, y)) return true;
  }
  return false;
}

// Clavier AZERTY. false = annulation ou verrouillage (out est alors efface).
// prefill : partir du contenu actuel de out (modification d'une entree)
static bool keyboard(const char* head, char* out, size_t size, bool secret, size_t minLen,
                     bool prefill = false) {
  static const char* LAYERS[3][4] = {
      {"1234567890", "azertyuiop", "qsdfghjklm", "wxcvbn.-_@"},
      {"1234567890", "AZERTYUIOP", "QSDFGHJKLM", "WXCVBN.-_@"},
      {"~`!@#$%^&*", "()-_=+[]{}", ";:'\",.<>/?", "\\|"}};
  const Btn cancel{0, 204, 64, 36}, shift{64, 204, 48, 36}, sym{112, 204, 48, 36},
      space{160, 204, 64, 36}, del{224, 204, 48, 36}, ok{272, 204, 48, 36};
  int layer = 0;
  size_t len = 0;
  if (prefill) {
    out[size - 1] = 0;
    len = strlen(out);
    memset(out + len, 0, size - len);
  } else {
    wipe(out, size);
  }

  auto field = [&]() {
    char shown[COLS + 1];
    size_t start = len > COLS ? len - COLS : 0;
    size_t n = len - start;
    for (size_t i = 0; i < n; i++)
      shown[i] = (secret && start + i + 1 < len) ? '*' : out[start + i];
    shown[n] = 0;
    lcd.fillRect(0, 26, 320, 32, C_BG);
    frame(2, 28, 316, 28, C_GRID, C_BG);
    wrapped(shown, 33, secret ? C_GREEN : C_TEXT);
    if (n < COLS) lcd.fillRect(11 + n * CELL, 52, CELL - 2, 2, C_CYAN);  // curseur
    wipe(shown, sizeof(shown));
  };
  auto keys = [&]() {
    forgetBtns();  // les couches n'ont pas toutes le meme nombre de touches
    lcd.fillRect(0, 60, 320, 180, C_BG);
    for (int r = 0; r < 4; r++)
      for (int c = 0; c < (int)strlen(LAYERS[layer][r]); c++) {
        char k[2] = {LAYERS[layer][r][c], 0};
        drawBtn(Btn{c * 32, 60 + r * 36, 32, 36}, k);
      }
    drawBtn(cancel, "ESC", T_DANGER);  // 5 lettres ne tiennent pas en grand dans 64 px
    drawBtn(shift, "MAJ", layer == 1 ? T_ON : T_NAV);
    drawBtn(sym, "#+=", layer == 2 ? T_ON : T_NAV);
    drawBtn(space, "ESP", T_NAV);
    drawBtn(del, "<-", T_NAV);
    drawBtn(ok, "OK", T_ON);
  };

  title(head);
  field();
  keys();
  int x, y;
  while (waitTap(x, y)) {
    char c = 0;
    if (y >= 60 && y < 204) {
      int r = (y - 60) / 36, col = x / 32;
      if (col >= 0 && col < (int)strlen(LAYERS[layer][r])) c = LAYERS[layer][r][col];
    } else if (space.hit(x, y)) {
      c = ' ';
    } else if (shift.hit(x, y)) {
      layer = layer == 1 ? 0 : 1;
      keys();
    } else if (sym.hit(x, y)) {
      layer = layer == 2 ? 0 : 2;
      keys();
    } else if (del.hit(x, y) && len) {
      out[--len] = 0;
      field();
    } else if (cancel.hit(x, y)) {
      break;
    } else if (ok.hit(x, y)) {
      if (len >= minLen) return true;
      char msg[40];
      snprintf(msg, sizeof(msg), "Minimum %u caracteres", (unsigned)minLen);
      header(msg, C_RED);
    }
    if (c && len + 1 < size) {
      out[len++] = c;
      field();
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

static bool writeVerified(const char* path, const uint8_t* buf) {
  FILE* f = fopen(path, "wb");
  if (!f) return false;
  bool ok = fwrite(buf, 1, VAULT_FILE_SIZE, f) == VAULT_FILE_SIZE;
  ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
  ok = fclose(f) == 0 && ok;
  if (!ok) return false;
  f = fopen(path, "rb");
  if (!f) return false;
  uint8_t chunk[256];
  for (size_t off = 0; ok && off < VAULT_FILE_SIZE;) {
    size_t want = min(sizeof(chunk), VAULT_FILE_SIZE - off);
    ok = fread(chunk, 1, want, f) == want && memcmp(chunk, buf + off, want) == 0;
    off += want;
  }
  ok = ok && fgetc(f) == EOF;
  fclose(f);
  return ok;
}

static bool readVaultFile(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) return false;
  bool ok = fread(fileBuf, 1, VAULT_FILE_SIZE, f) == VAULT_FILE_SIZE && fgetc(f) == EOF;
  fclose(f);
  return ok;
}

// Ecriture atomique : fichier temporaire puis renommage
static bool writeFlash(const uint8_t* buf) {
  return writeVerified(TMP_PATH, buf) && rename(TMP_PATH, VAULT_PATH) == 0;
}

// Enregistre le coffre. En cas d'echec : verrouillage, la flash fait foi
static bool commit() {
  if (!unlocked) return false;  // ne jamais ecrire un coffre efface
  uint8_t iv[12];
  esp_fill_random(iv, sizeof(iv));
  if (vaultSeal(vault, vKey, vSalt, vIter, iv, fileBuf) && writeFlash(fileBuf)) return true;
  message("ERREUR", "Echec d'ecriture : modification annulee");
  lockVault();
  return false;
}

// La carte SD partage le bus SPI de l'ecran, deja initialise
static bool sdBegin() {
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI2_HOST;
  host.max_freq_khz = 4000;
  sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
  dev.gpio_cs = (gpio_num_t)PIN_SD_CS;
  dev.host_id = SPI2_HOST;
  esp_vfs_fat_sdmmc_mount_config_t cfg = {};
  cfg.format_if_mount_failed = false;
  cfg.max_files = 2;
  if (esp_vfs_fat_sdspi_mount("/sd", &host, &dev, &cfg, &sdCard) == ESP_OK) return true;
  message("Carte SD", "Carte absente ou illisible (FAT32)");
  return false;
}

static void sdEnd() { esp_vfs_fat_sdcard_unmount("/sd", sdCard); }

static void backupSD() {
  if (!readVaultFile(VAULT_PATH)) { message("ERREUR", "Coffre illisible"); return; }
  if (!sdBegin()) return;
  bool ok = true;
  if (fileExists(SD_PATH)) {
    if (fileExists(SD_OLD)) remove(SD_OLD);
    ok = rename(SD_PATH, SD_OLD) == 0;
  }
  ok = ok && writeVerified(SD_PATH, fileBuf);
  sdEnd();
  message("Carte SD", ok ? "Sauvegarde chiffree : /cydvault.bin" : "Echec de la sauvegarde");
}

static void restoreSD() {
  if (!sdBegin()) return;
  bool ok = readVaultFile(SD_PATH);
  sdEnd();
  if (!ok) { message("Carte SD", "/cydvault.bin absent ou invalide"); return; }

  char master[MASTER_LEN];
  if (!keyboard("MdP de la sauvegarde", master, sizeof(master), true, 1)) return;
  busy("VERIFICATION...");
  uint8_t key[32], salt[16];
  uint32_t iter;
  ok = vaultOpen(fileBuf, VAULT_FILE_SIZE, master, restoreTmp, key, salt, iter);
  unsigned count = ok ? restoreTmp.count : 0;
  wipe(master, sizeof(master));
  wipe(key, sizeof(key));
  wipe(&restoreTmp, sizeof(restoreTmp));
  if (!ok) { message("Restauration", "Mot de passe faux ou fichier altere"); return; }

  char msg[52];
  snprintf(msg, sizeof(msg), "Remplacer le coffre par %u entree(s) ?", count);
  if (!confirmBox("Restauration", msg)) return;
  ok = writeFlash(fileBuf);
  lockVault();
  message("Restauration", ok ? "OK. Deverrouillez le coffre." : "Echec : coffre inchange");
}

// ---------------------------------------------------------------- Acces
static bool newMaster(char* master, size_t size) {
  char again[MASTER_LEN];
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
  char master[MASTER_LEN];
  if (!newMaster(master, sizeof(master))) return;
  busy("CREATION...");
  lockVault();
  esp_fill_random(vSalt, sizeof(vSalt));
  vIter = KDF_ITER;
  unlocked = deriveKey(master, vSalt, vIter, vKey);
  wipe(master, sizeof(master));
  if (unlocked) commit();
}

static void saveFails(uint32_t n) {
  nvs_set_u32(prefs, "fails", n);
  nvs_commit(prefs);
}

static void unlockVault() {
  char master[MASTER_LEN];
  if (!keyboard("Mot de passe maitre", master, sizeof(master), true, 1)) return;

  // Delai croissant a partir de 3 echecs, conserve apres redemarrage
  uint32_t fails = 0;
  nvs_get_u32(prefs, "fails", &fails);  // reste a 0 si absent
  if (fails >= 3) {
    uint32_t wait = std::min<uint32_t>(300, 5u << std::min<uint32_t>(fails - 3, 6));
    for (; wait; wait--) {
      char msg[32];
      snprintf(msg, sizeof(msg), "%u s", (unsigned)wait);
      title("ACCES BLOQUE");
      panel("ANTI-FORCE BRUTE", "Trop d'essais : patientez", C_RED);
      centered(msg, 186, F_HUGE, C_RED);
      delay(1000);
    }
  }
  saveFails(fails + 1);  // compte avant l'essai
  busy("DECHIFFREMENT...");
  unlocked = readVaultFile(VAULT_PATH) &&
             vaultOpen(fileBuf, VAULT_FILE_SIZE, master, vault, vKey, vSalt, vIter);
  wipe(master, sizeof(master));
  if (unlocked) saveFails(0);
  else message("Refuse", "Mot de passe faux ou coffre altere");
}

static void changeMaster() {
  char master[MASTER_LEN];
  if (!keyboard("MdP maitre actuel", master, sizeof(master), true, 1)) return;
  busy("VERIFICATION...");
  uint8_t key[32];
  bool ok = deriveKey(master, vSalt, vIter, key) && memcmp(key, vKey, 32) == 0;
  wipe(master, sizeof(master));
  wipe(key, sizeof(key));
  if (!ok) { message("Refuse", "Mot de passe actuel faux"); return; }
  if (!newMaster(master, sizeof(master)) || !unlocked) { wipe(master, sizeof(master)); return; }
  busy("CHIFFREMENT...");
  esp_fill_random(vSalt, sizeof(vSalt));
  vIter = KDF_ITER;
  ok = deriveKey(master, vSalt, vIter, vKey);
  wipe(master, sizeof(master));
  if (!ok) { lockVault(); return; }
  if (commit()) message("OK", "Refaites une sauvegarde SD");
}

// ---------------------------------------------------------------- Entrees
// password == nullptr : saisie manuelle
static bool addEntry(const char* password) {
  if (vault.count >= MAX_ENTRIES) { message("Coffre plein", "Supprimez une entree"); return false; }
  Entry e;
  memset(&e, 0, sizeof(e));
  bool ok = keyboard("Nom du site", e.name, sizeof(e.name), false, 1) &&
            keyboard("Identifiant (option)", e.user, sizeof(e.user), false, 0);
  if (ok) {
    if (password) strlcpy(e.pwd, password, sizeof(e.pwd));
    else ok = keyboard("Mot de passe", e.pwd, sizeof(e.pwd), false, 1);
  }
  if (ok && unlocked) {
    vault.e[vault.count++] = e;
    ok = commit();
    if (ok) message("OK", "Entree enregistree");
  }
  wipe(&e, sizeof(e));
  return ok;
}

// Mot de passe en QR code, pour le scanner avec un telephone
static void qrScreen(const Entry& e) {
  title(e.name);
  lcd.fillRect(62, 28, 196, 196, TFT_WHITE);  // marge blanche autour du code
  lcd.qrcode(e.pwd, 72, 38, 176, 1, false);   // version agrandie selon la longueur
  footer("NE PAS PHOTOGRAPHIER", "TOUCHER = FERMER");
  int x, y;
  waitTap(x, y);  // n'importe ou ; le verrouillage auto reste actif
  lcd.fillRect(62, 28, 196, 196, C_BG);  // pas de QR laisse a l'ecran
}

static void generatorScreen(int target = -1);

// Modifie un champ. Copie de travail : rien n'est change si on annule
static void editField(int index, int field) {
  static const char* HEADS[3] = {"Nom du site", "Identifiant (option)", "Mot de passe"};
  Entry e = vault.e[index];
  char* buf = field == 0 ? e.name : field == 1 ? e.user : e.pwd;
  size_t size = field == 0 ? sizeof(e.name) : field == 1 ? sizeof(e.user) : sizeof(e.pwd);
  if (keyboard(HEADS[field], buf, size, false, field == 1 ? 0 : 1, true) && unlocked) {
    vault.e[index] = e;
    if (commit()) message("OK", "Entree modifiee");
  }
  wipe(&e, sizeof(e));
}

static void editEntry(int index) {
  const Btn b[5] = {{10, 30, 300, 34}, {10, 68, 300, 34}, {10, 106, 300, 34},
                    {10, 144, 300, 34}, {10, 186, 300, 34}};
  int x, y;
  while (unlocked) {
    title("MODIFIER");
    menuBtn(b[0], "NOM DU SITE");
    menuBtn(b[1], "IDENTIFIANT");
    menuBtn(b[2], "MOT DE PASSE", T_GO, "CLAVIER");
    menuBtn(b[3], "MDP GENERE", T_GO, "ALEA");
    menuBtn(b[4], "RETOUR", T_NAV);
    footer(vault.e[index].name, "ANNULER = INCHANGE");
    if (!waitTap(x, y)) return;
    for (int f = 0; f < 3; f++)
      if (b[f].hit(x, y)) editField(index, f);
    if (b[3].hit(x, y)) generatorScreen(index);
    if (b[4].hit(x, y)) return;
  }
}

static void showEntry(int index) {
  bool visible = false;
  const Btn back{0, 200, 64, 40}, view{64, 200, 64, 40}, qr{128, 200, 64, 40},
      edit{192, 200, 64, 40}, remove{256, 200, 64, 40};
  int x, y;
  while (unlocked) {
    const Entry& e = vault.e[index];
    title(e.name);
    centered("// IDENTIFIANT", 38, F_TINY, C_MUTED);
    wrapped(e.user[0] ? e.user : "-", 50, C_TEXT);
    centered("// MOT DE PASSE", 102, F_TINY, C_MUTED);
    if (visible) wrappedPwd(e.pwd, 114);
    else wrapped("****************", 114, C_GREEN);
    drawBtn(back, "RETOUR", T_NAV, F_SMALL);
    drawBtn(view, visible ? "CACHER" : "VOIR", T_GO, F_SMALL);
    drawBtn(qr, "QR", T_GO, F_SMALL);
    drawBtn(edit, "MODIF.", T_NAV, F_SMALL);
    drawBtn(remove, "SUPPR.", T_DANGER, F_SMALL);
    if (!waitTap(x, y)) return;
    if (back.hit(x, y)) return;
    if (view.hit(x, y)) visible = !visible;
    if (qr.hit(x, y)) qrScreen(e);
    if (edit.hit(x, y)) editEntry(index);
    if (remove.hit(x, y) && confirmBox("Supprimer ?", "Suppression definitive") && unlocked) {
      for (int i = index; i < vault.count - 1; i++) vault.e[i] = vault.e[i + 1];
      wipe(&vault.e[--vault.count], sizeof(Entry));
      commit();
      return;
    }
  }
}

static void listScreen() {
  constexpr int PER_PAGE = 5;
  int page = 0;
  const Btn back{0, 204, 160, 36}, prev{160, 204, 80, 36}, next{240, 204, 80, 36};
  int x, y;
  while (unlocked) {
    int pages = max(1, (vault.count + PER_PAGE - 1) / PER_PAGE);
    page = constrain(page, 0, pages - 1);
    char head[24];
    snprintf(head, sizeof(head), "COFFRE %d/%d", page + 1, pages);
    title(head);
    if (!vault.count) centered("COFFRE VIDE", 110, F_BIG, C_MUTED);
    for (int i = 0; i < PER_PAGE && page * PER_PAGE + i < vault.count; i++) {
      char tag[8];
      snprintf(tag, sizeof(tag), "#%02d", page * PER_PAGE + i + 1);
      menuBtn(Btn{2, 28 + i * 35, 316, 35}, vault.e[page * PER_PAGE + i].name, T_GO, tag);
    }
    drawBtn(back, "RETOUR", T_NAV);
    drawBtn(prev, "<", T_NAV);
    drawBtn(next, ">", T_NAV);
    if (!waitTap(x, y)) return;
    if (back.hit(x, y)) return;
    if (prev.hit(x, y)) page--;
    if (next.hit(x, y)) page++;
    if (y >= 28 && y < 28 + PER_PAGE * 35) {
      int idx = page * PER_PAGE + (y - 28) / 35;
      if (idx < vault.count) showEntry(idx);
    }
  }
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

// target >= 0 : remplace le mot de passe de cette entree au lieu d'en creer une
static void generatorScreen(int target) {
  static int len = 20;
  static uint8_t mask = 0x0F;
  static bool noAmbiguous = true;
  const char* LABELS[4] = {"a-z", "A-Z", "0-9", "#$&"};
  const Btn m4{0, 100, 56, 32}, m1{56, 100, 56, 32}, p1{208, 100, 56, 32}, p4{264, 100, 56, 32};
  const Btn amb{0, 168, 320, 30};
  const Btn back{0, 202, 100, 38}, again{100, 202, 100, 38}, save{200, 202, 120, 38};
  char pwd[PWD_LEN];
  size_t pool = generate(pwd, len, mask, noAmbiguous);
  int x, y;
  while (unlocked) {
    char info[40];
    int bits = (int)(len * log2f((float)pool));
    snprintf(info, sizeof(info), "GENERATEUR ~%d bits", bits);
    title(info);
    wrappedPwd(pwd, 30);
    // Jauge de robustesse (pleine a 128 bits)
    uint16_t gauge = bits < 60 ? C_RED : bits < 90 ? C_AMBER : C_GREEN;
    lcd.fillRect(10, 91, 300, 5, C_GRID);
    lcd.fillRect(10, 91, min(bits, 128) * 300 / 128, 5, gauge);
    drawBtn(m4, "-4");
    drawBtn(m1, "-1");
    snprintf(info, sizeof(info), " %d ", len);
    centered(info, 116, F_BIG, C_CYAN);
    drawBtn(p1, "+1");
    drawBtn(p4, "+4");
    for (int s = 0; s < 4; s++)
      drawBtn(Btn{s * 80, 134, 80, 32}, LABELS[s], mask & (1 << s) ? T_ON : T_OFF);
    drawBtn(amb, noAmbiguous ? "[x] SANS O0 Il1" : "[ ] SANS O0 Il1", noAmbiguous ? T_ON : T_OFF);
    uint8_t fs = target < 0 ? F_BIG : F_SMALL;  // "REMPLACER" ne tient pas en grand
    drawBtn(back, "RETOUR", T_NAV, fs);
    drawBtn(again, "AUTRE", T_NAV, fs);
    drawBtn(save, target < 0 ? "GARDER" : "REMPLACER", T_ON, fs);
    if (!waitTap(x, y)) break;

    bool regen = false;
    if (back.hit(x, y)) break;
    if (save.hit(x, y)) {
      if (target < 0) {
        if (addEntry(pwd)) break;
        continue;
      }
      if (confirmBox("Remplacer ?", "Ancien mot de passe perdu") && unlocked) {
        strlcpy(vault.e[target].pwd, pwd, sizeof(vault.e[target].pwd));
        if (commit()) message("OK", "Mot de passe remplace");
        break;
      }
      continue;
    }
    if (m4.hit(x, y)) { len -= 4; regen = true; }
    if (m1.hit(x, y)) { len -= 1; regen = true; }
    if (p1.hit(x, y)) { len += 1; regen = true; }
    if (p4.hit(x, y)) { len += 4; regen = true; }
    if (y >= 134 && y < 166) {
      uint8_t m = mask ^ (1 << constrain(x / 80, 0, 3));
      if (m) { mask = m; regen = true; }
    }
    if (amb.hit(x, y)) { noAmbiguous = !noAmbiguous; regen = true; }
    if (again.hit(x, y)) regen = true;
    if (regen) {
      len = constrain(len, 8, (int)PWD_LEN - 1);
      pool = generate(pwd, len, mask, noAmbiguous);
    }
  }
  wipe(pwd, sizeof(pwd));
}

// ---------------------------------------------------------------- Menus
static void calibrate() {
  uint16_t cal[8];
  forgetBtns();
  lcd.fillScreen(C_BG);
  centered("TOUCHEZ LES 4 REPERES", 120, F_BIG, C_CYAN);
  lcd.calibrateTouch(cal, C_GREEN, C_BG, 20);
  nvs_set_blob(prefs, "cal", cal, sizeof(cal));
  nvs_commit(prefs);
}

static void settingsScreen() {
  const Btn b[5] = {{10, 30, 300, 34}, {10, 68, 300, 34}, {10, 106, 300, 34},
                    {10, 144, 300, 34}, {10, 186, 300, 34}};
  int x, y;
  while (unlocked) {
    title("REGLAGES");
    menuBtn(b[0], "SAUVEGARDER SUR SD");
    menuBtn(b[1], "RESTAURER DEPUIS SD");
    menuBtn(b[2], "CHANGER MDP MAITRE");
    menuBtn(b[3], "CALIBRER LE TACTILE");
    menuBtn(b[4], "RETOUR", T_NAV);
    footer("SAUVEGARDE CHIFFREE", "FAT32");
    if (!waitTap(x, y)) return;
    if (b[0].hit(x, y)) backupSD();
    else if (b[1].hit(x, y)) restoreSD();
    else if (b[2].hit(x, y)) changeMaster();
    else if (b[3].hit(x, y)) calibrate();
    else if (b[4].hit(x, y)) return;
  }
}

static void homeScreen() {
  const Btn b[5] = {{10, 30, 300, 34}, {10, 68, 300, 34}, {10, 106, 300, 34},
                    {10, 144, 300, 34}, {10, 186, 300, 34}};
  char count[24];
  snprintf(count, sizeof(count), "%u/%d", (unsigned)vault.count, MAX_ENTRIES);
  title("CYD//VAULT");
  menuBtn(b[0], "GENERER", T_GO, "[01]");
  menuBtn(b[1], "MON COFFRE", T_GO, count);
  menuBtn(b[2], "AJOUTER A LA MAIN", T_GO, "[03]");
  menuBtn(b[3], "REGLAGES", T_NAV, "[04]");
  menuBtn(b[4], "VERROUILLER", T_DANGER);
  footer("SESSION SECURISEE", "AUTO-LOCK 2:00");
  int x, y;
  if (!waitTap(x, y)) return;
  if (b[0].hit(x, y)) generatorScreen();
  else if (b[1].hit(x, y)) listScreen();
  else if (b[2].hit(x, y)) addEntry(nullptr);
  else if (b[3].hit(x, y)) settingsScreen();
  else if (b[4].hit(x, y)) lockVault();
}

static void lockedScreen() {
  bool exists = fileExists(VAULT_PATH);
  const Btn primary{60, 136, 200, 42}, restore{80, 186, 160, 34};
  title("CYD//VAULT");
  grid();
  padlock(160, 62);
  lcd.fillRect(80, 106, 160, 18, C_BG);
  centered("[ ACCES RESTREINT ]", 115, F_SMALL, C_CYAN);
  drawBtn(primary, exists ? "DEVERROUILLER" : "CREER UN COFFRE", T_ON);
  drawBtn(restore, "RESTAURER SD", T_NAV);
  footer("AES-256-GCM", "HORS LIGNE");
  int x, y;
  if (!waitTap(x, y)) return;
  if (primary.hit(x, y)) exists ? unlockVault() : createVault();
  else if (restore.hit(x, y)) restoreSD();
}

static void initHardware() {
  // WiFi/BT jamais demarres : source d'entropie materielle pour esp_random()
  bootloader_random_enable();

  gpio_config_t in = {};
  in.pin_bit_mask = 1ULL << PIN_BOOT;
  in.mode = GPIO_MODE_INPUT;
  in.pull_up_en = GPIO_PULLUP_ENABLE;
  gpio_config(&in);

  // Bus partage : desactiver toutes les puces avant de l'initialiser
  for (int cs : {PIN_LCD_CS, PIN_TOUCH_CS, PIN_SD_CS}) {
    gpio_reset_pin((gpio_num_t)cs);
    gpio_set_direction((gpio_num_t)cs, GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)cs, 1);
  }
  // Bus initialise ici avec des transferts assez grands pour la carte SD.
  // LovyanGFX signalera ensuite qu'il est deja initialise : c'est normal.
  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_MOSI;
  bus.miso_io_num = PIN_MISO;
  bus.sclk_io_num = PIN_SCK;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = 4096;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

  lcd.init();
  lcd.setRotation(1);
  lcd.setBrightness(200);

  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());  // reglages seuls, pas le coffre
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);
  ESP_ERROR_CHECK(nvs_open("cydvault", NVS_READWRITE, &prefs));
}

extern "C" void app_main() {
  initHardware();

  // Bouton BOOT maintenu juste apres le demarrage = recalibrage
  splash();
  delay(1500);
  uint16_t cal[8];
  size_t size = sizeof(cal);
  bool saved = nvs_get_blob(prefs, "cal", cal, &size) == ESP_OK && size == sizeof(cal);
  if (gpio_get_level((gpio_num_t)PIN_BOOT) == 0 || !saved) calibrate();
  size = sizeof(cal);
  ESP_ERROR_CHECK(nvs_get_blob(prefs, "cal", cal, &size));
  lcd.setTouchCalibrate(cal);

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

  for (;;) {
    if (unlocked) homeScreen();
    else lockedScreen();
    delay(10);
  }
}
