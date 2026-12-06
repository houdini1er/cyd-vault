// Simulateur PC : rejoue une suite de touches et enregistre une capture PNG de chaque ecran
// dans ./captures/. Uniquement pour la documentation et les essais, jamais sur la carte.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <string>
#include <vector>

#include "platform.h"

namespace plat {

struct Step {
  int key;  // 0 = delai ecoule
  std::string shot;
};
static std::vector<Step> steps;
static size_t pos = 0;
static lgfx::LGFX_Sprite* last = nullptr;

static void key(int k, const char* shot = "") { steps.push_back({k, shot}); }
static void type(const char* s) {
  for (; *s; s++) key((unsigned char)*s);
}
static void line(const char* s) {
  type(s);
  key(K_ENTER);
}
// Menu principal : la selection reste en memoire, on y va par fleches
static int homeSel = 0;
static void home(int target, const char* shot = "") {
  while (homeSel < target) { key(K_DOWN); homeSel++; }
  while (homeSel > target) { key(K_UP); homeSel--; }
  key(K_ENTER, shot);
}
static void down(int n) {
  for (int i = 0; i < n; i++) key(K_DOWN);
}
static void addManual(const char* name, const char* user, const char* pwd) {
  home(3);  // AJOUTER
  line(name);
  line(user);
  line(pwd);
  key(K_ENTER);  // message OK
}

static void scenario() {
  const char* master = "cheval-correct-2026";
  key(0, "01-demarrage");
  key(K_ENTER, "02-verrouille-vide");  // CREER
  key(K_ENTER, "03-avertissement");
  type(master);
  key(K_ENTER, "04-mdp-maitre");
  line(master);
  home(0, "05-menu");                 // GENERER
  key(K_TAB, "06-generateur");
  key(K_ENTER, "07-phrase");           // GARDER
  line("nas-maison");
  line("");
  key(K_ENTER);                        // message OK
  home(3);
  line("banque-pos");
  type("jean.dupont@mail.fr");
  key(K_ENTER, "08-saisie");
  line("Xk7!pL2?vQ9z");
  key(K_ENTER);
  addManual("amazon", "jean.dupont@mail.fr", "Bt5-wq8y");
  addManual("github", "jdupont", "gh-89dk2lq");
  addManual("impots", "1234567890123", "Fisc@l2026");
  addManual("free", "jdupont", "fr33box");
  addManual("ameli", "1840575123456", "Sant3-ok");
  addManual("laposte", "jean.dupont", "colis-9876");
  addManual("orange", "jean.dupont@mail.fr", "Or4nge!x");
  addManual("wifi-maison", "", "longue-phrase-wifi");
  addManual("doctolib", "jean.dupont@mail.fr", "rdv-m3decin");
  home(1, "09-menu-rempli");          // COFFRE
  key(K_ENTER, "10-coffre");           // amazon
  key('v', "11-entree");
  key('2', "12-entree-visible");       // 2FA
  line("JBSWY3DPEHPK3PXP");
  key('2');
  key(K_ESC, "13-code-2fa");
  key('u');
  key(K_ESC, "14-usb");
  key(K_ESC);
  type("git");
  key(K_ENTER, "15-recherche");
  key('2');
  line("GEZDGNBVGY3TQOJQ");
  key(K_ESC);
  key(K_ESC);
  type("doc");
  key(K_ENTER);
  key('2');
  line("MFRGGZDFMZTWQ2LK");
  key(K_ESC);
  key(K_ESC);
  key(K_ESC);
  home(2);
  key(K_ESC, "16-codes-2fa");
  home(4);
  down(4);
  key(K_ENTER, "17-reglages");          // DATE ET HEURE
  key(K_ESC, "18-date-heure");
  for (int i = 0; i < 4; i++) key(K_UP);
  key(K_ENTER);                        // SAUVEGARDER
  key(K_ENTER, "19-support");
  key(K_ENTER, "20-sauvegarde");
  key(K_ESC);
  home(5);                             // VERROUILLER
  key(K_ENTER, "21-verrouille");
  line("cheval");
  key(K_ENTER, "22-refuse");
}

bool init(int, char**) {
  if (system("rm -rf simdata && mkdir -p simdata/usb captures") != 0) return false;
  scenario();
  return true;
}

void present(lgfx::LGFX_Sprite& img) { last = &img; }

static void shot(const std::string& name) {
  if (!last) return;
  size_t len;
  void* png = last->createPng(&len, 0, 0, W, H);
  std::string path = "captures/" + name + ".png";
  FILE* f = fopen(path.c_str(), "wb");
  if (f) {
    fwrite(png, 1, len, f);
    fclose(f);
  }
  free(png);
  printf("capture %s\n", path.c_str());
}

int readKey(int) {
  if (pos >= steps.size()) {
    shutdown();
    exit(0);
  }
  const Step& s = steps[pos++];
  if (!s.shot.empty()) shot(s.shot);
  return s.key;
}

void backlight(bool) {}
void shutdown() {}
bool stopRequested() { return false; }

const char* dataDir() {
  mkdir("simdata", 0700);
  return "simdata";
}

int batteryPercent(bool& charging) {
  charging = false;
  return 87;
}
int radioState() { return 0; }
bool blockRadios() { return true; }
bool remoteSession() { return false; }
bool setClock(int64_t) { return true; }

int listMedia(Media* out, int max) {
  if (max < 2) return 0;
  snprintf(out[0].path, sizeof(out[0].path), "simdata/usb");
  snprintf(out[0].label, sizeof(out[0].label), "USB sda1");
  snprintf(out[1].path, sizeof(out[1].path), "simdata");
  snprintf(out[1].label, sizeof(out[1].label), "INTERNE (meme carte)");
  return 2;
}
void releaseMedia() {}

bool hidSupported() { return true; }
bool hidBegin(uint32_t) { return true; }
bool hidCapsLock() { return false; }
bool hidReport(uint8_t, uint8_t) { return true; }
void hidEnd() {}

}  // namespace plat
