// Interface materielle de l'edition CardputerZero (Linux, Raspberry Pi CM0).
// Deux implementations : platform_linux.cpp (la carte) et platform_sim.cpp (captures sur PC).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <M5GFX.h>

// Touches renvoyees par plat::readKey : caracteres ASCII imprimables, ou l'une de celles-ci
enum Key : int {
  K_BS = 8,
  K_TAB = 9,
  K_ENTER = 13,
  K_ESC = 27,
  K_DEL = 127,
  K_UP = 0x100,
  K_DOWN,
  K_LEFT,
  K_RIGHT,
};

namespace plat {

constexpr int W = 320, H = 170;

// Ecran et clavier. false : materiel introuvable (message deja affiche sur la console)
bool init(int argc, char** argv);
// Copie l'image a l'ecran
void present(lgfx::LGFX_Sprite& img);
// Touche suivante. 0 = delai ecoule (timeoutMs < 0 : attente sans fin), -1 = arret demande
int readKey(int timeoutMs);
void backlight(bool on);
// Efface l'ecran et rend la console
void shutdown();
// true si un signal d'arret (SIGTERM, Ctrl+C) est arrive
bool stopRequested();

// Repertoire prive des donnees (coffre, reglages), cree en 0700
const char* dataDir();

// -1 = pas de jauge
int batteryPercent(bool& charging);
// 0 = Wi-Fi et Bluetooth coupes, 1 = au moins une radio active, -1 = inconnu
int radioState();
// Coupe Wi-Fi et Bluetooth (rfkill). false si refuse (droits)
bool blockRadios();
// true si le programme a ete lance depuis une connexion SSH
bool remoteSession();
// Regle l'horloge systeme et l'horloge sauvegardee (RTC). false si refuse (droits)
bool setClock(int64_t utc);

// Supports pour la sauvegarde : cle USB ou carte montee, et repertoire interne en dernier.
// Les cles non montees sont montees le temps de l'operation (si droits root)
struct Media {
  char path[160];
  char label[48];
};
int listMedia(Media* out, int max);
void releaseMedia();

// Saisie USB : la carte se presente comme un clavier (gadget HID Linux, /dev/hidg0)
bool hidSupported();
bool hidBegin(uint32_t timeoutMs);  // active le gadget et attend le PC
bool hidCapsLock();
bool hidReport(uint8_t mod, uint8_t key);  // key = 0 : touches relachees
void hidEnd();

}  // namespace plat
