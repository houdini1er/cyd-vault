// Disposition clavier AZERTY francaise (Windows) : caractere -> touche USB HID + modificateurs.
// Un clavier USB envoie des positions de touches ; c'est le PC qui les traduit selon sa disposition.
#pragma once
#include <stdint.h>

constexpr uint8_t KB_SHIFT = 0x02;  // Maj gauche
constexpr uint8_t KB_ALTGR = 0x40;  // Alt droite = AltGr sous Windows

constexpr uint8_t KEY_ENTER = 0x28, KEY_TAB = 0x2B, KEY_SPACE = 0x2C;

struct KbStroke {
  uint8_t key;   // code HID (position sur un clavier US)
  uint8_t mod;   // KB_SHIFT, KB_ALTGR ou 0
  bool dead;     // touche morte : il faut ajouter un espace pour obtenir le caractere seul
};

// false si le caractere n'existe pas sur un clavier AZERTY
inline bool azertyStroke(char c, KbStroke& k) {
  k = {0, 0, false};
  if (c >= 'a' && c <= 'z') {
    switch (c) {  // lettres deplacees par rapport au QWERTY
      case 'a': k.key = 0x14; break;  // position du Q
      case 'q': k.key = 0x04; break;  // position du A
      case 'z': k.key = 0x1A; break;  // position du W
      case 'w': k.key = 0x1D; break;  // position du Z
      case 'm': k.key = 0x33; break;  // position du ;
      default: k.key = (uint8_t)(0x04 + (c - 'a'));
    }
    return true;
  }
  if (c >= 'A' && c <= 'Z') {
    if (!azertyStroke((char)(c + 32), k)) return false;
    k.mod = KB_SHIFT;
    return true;
  }
  if (c >= '1' && c <= '9') {  // chiffres : Maj sur la rangee du haut
    k.key = (uint8_t)(0x1E + (c - '1'));
    k.mod = KB_SHIFT;
    return true;
  }
  static const struct {
    char c;
    uint8_t key, mod;
    bool dead;
  } T[] = {
      {'0', 0x27, KB_SHIFT, false}, {' ', 0x2C, 0, false},        {'\t', 0x2B, 0, false},
      {'\n', 0x28, 0, false},       {'&', 0x1E, 0, false},        {'"', 0x20, 0, false},
      {'\'', 0x21, 0, false},       {'(', 0x22, 0, false},        {'-', 0x23, 0, false},
      {'_', 0x25, 0, false},        {')', 0x2D, 0, false},        {'=', 0x2E, 0, false},
      {'+', 0x2E, KB_SHIFT, false}, {'$', 0x30, 0, false},        {'%', 0x34, KB_SHIFT, false},
      {'*', 0x31, 0, false},        {',', 0x10, 0, false},        {'?', 0x10, KB_SHIFT, false},
      {';', 0x36, 0, false},        {'.', 0x36, KB_SHIFT, false}, {':', 0x37, 0, false},
      {'/', 0x37, KB_SHIFT, false}, {'!', 0x38, 0, false},        {'<', 0x64, 0, false},
      {'>', 0x64, KB_SHIFT, false}, {'~', 0x1F, KB_ALTGR, true},  {'#', 0x20, KB_ALTGR, false},
      {'{', 0x21, KB_ALTGR, false}, {'[', 0x22, KB_ALTGR, false}, {'|', 0x23, KB_ALTGR, false},
      {'`', 0x24, KB_ALTGR, true},  {'\\', 0x25, KB_ALTGR, false}, {'^', 0x26, KB_ALTGR, false},
      {'@', 0x27, KB_ALTGR, false}, {']', 0x2D, KB_ALTGR, false}, {'}', 0x2E, KB_ALTGR, false},
  };
  for (const auto& t : T)
    if (t.c == c) {
      k = {t.key, t.mod, t.dead};
      return true;
    }
  return false;
}
