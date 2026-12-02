// Scenario du simulateur : cree un coffre, ajoute des entrees, parcourt tous les ecrans.
// Voir README (section Simulateur) pour la commande de compilation.
#include <chrono>
#include <map>
#include <vector>
#include "sim_platform.h"

SimM5 M5;
const char* WORDS_START;
const char* WORDS_END;
static std::map<std::string, int64_t> nvs;
static const char* OUT = "captures";

std::string simPath(const char* p) {
  std::string s(p);
  if (s.rfind("/lfs/", 0) == 0 || s.rfind("/sd/", 0) == 0) return "simfs" + s;
  return s;
}

int64_t esp_timer_get_time() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

template <typename T> static esp_err_t getv(const char* k, T* v) {
  auto it = nvs.find(k);
  if (it == nvs.end()) return ESP_FAIL;
  *v = (T)it->second;
  return ESP_OK;
}
esp_err_t nvs_get_u32(nvs_handle_t, const char* k, uint32_t* v) { return getv(k, v); }
esp_err_t nvs_get_i32(nvs_handle_t, const char* k, int32_t* v) { return getv(k, v); }
esp_err_t nvs_get_u8(nvs_handle_t, const char* k, uint8_t* v) { return getv(k, v); }
esp_err_t nvs_set_u32(nvs_handle_t, const char* k, uint32_t v) { nvs[k] = v; return ESP_OK; }
esp_err_t nvs_set_i32(nvs_handle_t, const char* k, int32_t v) { nvs[k] = v; return ESP_OK; }
esp_err_t nvs_set_u8(nvs_handle_t, const char* k, uint8_t v) { nvs[k] = v; return ESP_OK; }

void SimM5::begin(const Cfg&) {
  Display.setColorDepth(16);
  Display.createSprite(960, 540);
  Display.fillScreen(0xFFFFFFu);
}

static void shot(const std::string& name) {
  size_t len;
  void* png = M5.Display.createPng(&len, 0, 0, 960, 540);
  std::string path = std::string(OUT) + "/" + name + ".png";
  FILE* f = ::fopen(path.c_str(), "wb");
  fwrite(png, 1, len, f);
  fclose(f);
  free(png);
  printf("capture %s\n", path.c_str());
}

static bool booted = false;
void vTaskDelay(uint32_t ms) {
  if (ms >= 1000 && !booted) {  // ecran de demarrage
    booted = true;
    shot("01-demarrage");
  }
}

// ---- Scenario
struct Tap { int x, y; std::string name; };
static std::vector<Tap> taps;
static size_t pos = 0;
static int layer = 0;

static void tap(int x, int y, const char* name = "") { taps.push_back({x, y, name}); }

// Saisie au clavier AZERTY de l'application
static void type(const char* s) {
  static const char* L0[4] = {"1234567890-_", "azertyuiop@.", "qsdfghjklm!?", "wxcvbn,;:/+="};
  static const char* L1[4] = {"1234567890-_", "AZERTYUIOP@.", "QSDFGHJKLM!?", "WXCVBN,;:/+="};
  for (; *s; s++) {
    if (*s == ' ') { tap(520, 495); continue; }
    bool up = *s >= 'A' && *s <= 'Z';
    bool lo = *s >= 'a' && *s <= 'z';
    if ((up && layer != 1) || (lo && layer != 0)) { tap(200, 495); layer = up ? 1 : 0; }
    const char** L = layer ? L1 : L0;
    for (int r = 0; r < 4; r++) {
      const char* p = strchr(L[r], *s);
      if (p) { tap((int)(p - L[r]) * 80 + 40, 146 + r * 76 + 38); break; }
    }
  }
}
static void ok() { tap(880, 495); layer = 0; }

static void addManual(const char* name, const char* user, const char* pwd) {
  tap(165, 365);  // AJOUTER
  type(name); ok();
  type(user); ok();
  type(pwd); ok();
  tap(480, 415);  // message OK
}

static void scenario() {
  const char* master = "cheval-correct-2026";
  tap(480, 345, "02-verrouille-vide");          // CREER UN COFFRE
  tap(480, 415, "03-avertissement");            // OK
  type(master); ok();
  type(master); ok();
  tap(165, 167, "04-menu");                     // GENERER
  tap(458, 98, "05-generateur");                // onglet PHRASE
  tap(798, 492, "06-phrase");                   // GARDER
  type("nas-maison"); ok();
  ok();                                         // identifiant vide
  tap(480, 415);                                // message OK
  tap(165, 365);                                // AJOUTER
  type("banque-pos"); ok();
  type("jean.dupont@mail.fr");
  taps.back().name = "07-clavier";
  ok();
  type("Xk7!pL2?vQ9z"); ok();
  tap(480, 415);
  addManual("amazon", "jean.dupont@mail.fr", "Bt5-wq8y");
  addManual("github", "jdupont", "gh-89dk2lq");
  addManual("impots", "1234567890123", "Fisc@l2026");
  addManual("free", "jdupont", "fr33box");
  addManual("ameli", "1840575123456", "Sant3-ok");
  addManual("laposte", "jean.dupont", "colis-9876");
  addManual("orange", "jean.dupont@mail.fr", "Or4nge!x");
  addManual("wifi-maison", "", "longue-phrase-wifi");
  addManual("netflix", "jean.dupont@mail.fr", "f1lms-du-soir");
  addManual("edf", "client-552", "Elec-2026");
  addManual("doctolib", "jean.dupont@mail.fr", "rdv-m3decin");
  addManual("sncf", "jdupont", "tgv-1ere");
  tap(480, 167, "08-menu-rempli");              // COFFRE
  tap(244, 94, "09-coffre");                    // 1re entree : amazon
  tap(237, 492, "10-entree");                   // VOIR
  tap(382, 492, "11-entree-visible");           // 2FA
  type("JBSWY3DPEHPK3PXP"); ok();
  tap(382, 492);                                // 2FA -> codes
  tap(158, 492, "12-code-2fa");                 // RETOUR
  tap(508, 492, "12b-usb-entree");              // USB
  tap(158, 492, "12c-usb");                     // RETOUR
  tap(672, 492);                                // CHANGER
  tap(205, 415, "13-changer");                  // GENERER
  tap(158, 492, "14-nouveau-mdp");              // RETOUR
  tap(99, 492);                                 // RETOUR entree
  for (int row : {0, 3}) {                      // 2FA aussi pour github et doctolib
    tap(row ? 244 : 716, 94 + row * 56);
    tap(382, 492);
    type(row ? "MFRGGZDFMZTWQ2LK" : "GEZDGNBVGY3TQOJQ"); ok();
    tap(99, 492);
  }
  tap(158, 501);                                // RETOUR liste
  tap(795, 167);                                // CODES 2FA
  tap(158, 501, "16-codes-2fa");                // RETOUR
  tap(480, 365);                                // REGLAGES
  tap(244, 113, "17-reglages");
  tap(480, 415, "18-sauvegarde-sd");            // OK message SD
  tap(244, 301);                                // DATE ET HEURE
  tap(158, 492, "19-date-heure");               // ANNULER
  tap(244, 395);                                // CALIBRER LE TACTILE
  tap(480, 300, "19a-calibration-debut");
  tap(90, 110, "19b-calibration");
  tap(480, 110); tap(870, 110); tap(90, 300); tap(480, 300); tap(870, 300);
  tap(90, 500); tap(480, 500); tap(870, 500);
  tap(200, 490); tap(700, 410);                 // essais sur l'ecran de test
  tap(158, 101, "19c-test-tactile");            // GARDER
  tap(716, 395);                                // RETOUR
  tap(795, 365);                                // VERROUILLER
  tap(480, 345, "20-verrouille");               // DEVERROUILLER
  type("cheval"); tap(880, 495, "21-mdp-maitre");
  tap(0, 0, "22-refuse");                       // fin
}

bool simNextTap(int& x, int& y) {
  if (pos >= taps.size()) exit(0);
  const Tap& t = taps[pos++];
  if (!t.name.empty()) shot(t.name);
  x = t.x;
  y = t.y;
  return true;
}

extern "C" void app_main();

int main() {
  static std::string words;
  FILE* f = ::fopen("../main/wordlist_eff.txt", "rb");
  if (!f) { puts("lancer depuis papers3/sim"); return 1; }
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) words.append(buf, n);
  fclose(f);
  WORDS_START = words.data();
  WORDS_END = words.data() + words.size();
  system("rm -rf simfs && mkdir -p simfs/lfs simfs/sd captures");
  if (sodium_init() < 0) return 1;
  scenario();
  app_main();
}
