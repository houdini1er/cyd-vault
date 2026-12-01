# CYD Vault

[![Release](https://img.shields.io/github/v/release/houdini1er/cyd-vault)](https://github.com/houdini1er/cyd-vault/releases/latest)
[![Licence](https://img.shields.io/github/license/houdini1er/cyd-vault)](LICENSE)

Générateur de mots de passe et coffre-fort chiffré **hors ligne** pour la carte NM-CYD-C5 (ESP32-C5, écran tactile 320×240).

- Coffre chiffré en AES-256-GCM, clé dérivée du mot de passe maître (PBKDF2)
- Wi-Fi et Bluetooth jamais démarrés
- Générateur basé sur le générateur aléatoire matériel, avec jauge d'entropie
- Délai croissant après plusieurs mots de passe faux, verrouillage automatique après 2 min
- Modification des entrées, affichage d'un mot de passe en QR code
- Sauvegarde et restauration chiffrées sur carte SD (FAT32)
- Interface au thème cyber-sécurité (LovyanGFX)

## Captures d'écran

> Rendus simulés : les écrans sont redessinés à partir du code de `main/main.cpp` (mêmes couleurs, positions et police que sur la carte), avec des données d'exemple. Ce ne sont pas des photos de l'écran.

> Le QR code affiche le mot de passe en clair : l'appli photo du téléphone peut le garder dans son historique ou proposer une recherche web. Préférez une appli de lecture QR hors ligne.

| Démarrage | Écran verrouillé | Déchiffrement |
|:-:|:-:|:-:|
| ![Démarrage](docs/captures/01-demarrage.png) | ![Écran verrouillé](docs/captures/02-verrouille.png) | ![Déchiffrement](docs/captures/03-dechiffrement.png) |
| **Menu principal** | **Générateur** | **Coffre** |
| ![Menu principal](docs/captures/04-menu.png) | ![Générateur](docs/captures/05-generateur.png) | ![Coffre](docs/captures/06-coffre.png) |
| **Entrée** | **Clavier** | **Anti-force brute** |
| ![Entrée](docs/captures/07-entree.png) | ![Clavier](docs/captures/08-clavier.png) | ![Anti-force brute](docs/captures/09-anti-force-brute.png) |
| **QR code** | **Modifier une entrée** | **Réglages** |
| ![QR code](docs/captures/10-qr-code.png) | ![Modifier une entrée](docs/captures/11-modifier.png) | ![Réglages](docs/captures/12-reglages.png) |

## Compiler et flasher

Prérequis : ESP-IDF 5.5.

```
idf.py build
idf.py -p COM6 flash
```

Les dépendances (LovyanGFX, littlefs) sont téléchargées automatiquement au premier build.

Si l'écran n'affiche pas les bonnes couleurs, voir les options commentées dans `main/CMakeLists.txt`.

> Un mot de passe maître oublié rend le coffre définitivement illisible.

## Licence

Distribué sous licence MIT, voir [LICENSE](LICENSE). Les bibliothèques téléchargées au build (LovyanGFX, littlefs) gardent leurs propres licences.
