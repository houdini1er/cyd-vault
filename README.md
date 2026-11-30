# CYD Vault

Générateur de mots de passe et coffre-fort chiffré **hors ligne** pour la carte NM-CYD-C5 (ESP32-C5, écran tactile 320×240).

- Coffre chiffré en AES-256-GCM, clé dérivée du mot de passe maître (PBKDF2)
- Wi-Fi et Bluetooth jamais démarrés
- Générateur basé sur le générateur aléatoire matériel, avec jauge d'entropie
- Délai croissant après plusieurs mots de passe faux, verrouillage automatique après 2 min
- Sauvegarde et restauration chiffrées sur carte SD (FAT32)
- Interface au thème cyber-sécurité (LovyanGFX)

## Compiler et flasher

Prérequis : ESP-IDF 5.5.

```
idf.py build
idf.py -p COM6 flash
```

Les dépendances (LovyanGFX, littlefs) sont téléchargées automatiquement au premier build.

Si l'écran n'affiche pas les bonnes couleurs, voir les options commentées dans `main/CMakeLists.txt`.

> Un mot de passe maître oublié rend le coffre définitivement illisible.
