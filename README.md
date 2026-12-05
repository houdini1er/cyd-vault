# CYD Vault

[![Release](https://img.shields.io/github/v/release/houdini1er/cyd-vault)](https://github.com/houdini1er/cyd-vault/releases/latest)
[![Licence](https://img.shields.io/github/license/houdini1er/cyd-vault)](LICENSE)

Générateur de mots de passe et coffre-fort chiffré **hors ligne** pour ESP32 : Wi-Fi et Bluetooth ne sont jamais démarrés, les mots de passe ne quittent pas la carte.

Trois éditions :

| | **CYD** (NM-CYD-C5) | **PaperS3** (M5Stack PaperS3) | **CardputerZero** (M5Stack) |
|---|---|---|---|
| Puce | ESP32-C5 | ESP32-S3, PSRAM 8 Mo | Raspberry Pi CM0, Linux |
| Écran | TFT couleur 320×240, tactile résistif | Encre électronique 960×540, tactile capacitif | LCD couleur 320×170, clavier physique |
| Chiffrement | AES-256-GCM, clé PBKDF2 | AES-256-GCM, clé **Argon2id** | AES-256-GCM, clé **Argon2id** (16 Mio) |
| Entrées | 50 | 200, avec accès par initiale | 200, avec recherche au clavier |
| Codes 2FA (TOTP) | – | ✓ (horloge sauvegardée) | ✓ |
| Phrases de passe | – | ✓ (liste EFF) | ✓ (liste EFF) |
| Saisie par USB (clavier) | – | ✓ (AZERTY français) | expérimental |
| Batterie | – | ✓, extinction automatique | ✓ |
| Dossier | [`main/`](main/) | [`papers3/`](papers3/README.md) | [`cardputer-zero/`](cardputer-zero/README.md) |
| Firmware | [v1.0.1](https://github.com/houdini1er/cyd-vault/releases/tag/v1.0.1) | [v2.0.0](https://github.com/houdini1er/cyd-vault/releases/tag/v2.0.0) | à compiler sur la carte |

> Un mot de passe maître oublié rend le coffre définitivement illisible, quelle que soit l'édition.

## Édition PaperS3

- Coffre chiffré en AES-256-GCM, clé dérivée par **Argon2id** (réglée pour environ 3 s de calcul)
- **Codes 2FA (TOTP)** hors ligne : code en cours, code suivant et temps restant
- **Phrases de passe** Diceware, ou mots de passe de 8 à 64 caractères, avec jauge de robustesse
- **Saisie par USB** : la carte se présente comme un clavier et tape identifiant, mot de passe ou code 2FA sur le PC
- Date et âge de chaque mot de passe, alerte au-delà d'un an
- Encre effacée à chaque verrouillage (2 min sans toucher), extinction matérielle après 1 min verrouillée
- Sauvegarde chiffrée sur carte SD, **import d'un coffre CYD**

| Écran verrouillé | Menu principal | Coffre |
|:-:|:-:|:-:|
| ![Écran verrouillé](docs/captures-papers3/02-verrouille.png) | ![Menu principal](docs/captures-papers3/03-menu-rempli.png) | ![Coffre](docs/captures-papers3/07-coffre.png) |
| **Générateur** | **Phrase de passe** | **Clavier** |
| ![Générateur](docs/captures-papers3/04-generateur.png) | ![Phrase de passe](docs/captures-papers3/05-phrase.png) | ![Clavier](docs/captures-papers3/06-clavier.png) |
| **Entrée** | **Code 2FA** | **Saisie USB** |
| ![Entrée](docs/captures-papers3/08-entree-visible.png) | ![Code 2FA](docs/captures-papers3/09-code-2fa.png) | ![Saisie USB](docs/captures-papers3/13-saisie-usb.png) |

> Rendus du simulateur PC (`papers3/sim/`) : même code de dessin que sur la carte, données d'exemple. Ce ne sont pas des photos de l'écran.

**Installer** : télécharger `cyd-vault-v2.0.0-papers3-complet.bin` depuis la [release v2.0.0](https://github.com/houdini1er/cyd-vault/releases/tag/v2.0.0), puis, avec Chrome ou Edge, l'écrire à l'adresse `0x0` sur https://espressif.github.io/esptool-js/. Sans rien installer sur le PC.

Documentation complète (premiers pas, 2FA, saisie USB, import CYD, compilation) : [`papers3/README.md`](papers3/README.md).

## Édition CardputerZero

Programme Linux pour la CardputerZero, avec les fonctions de l'édition PaperS3 et le **même format de coffre** : une sauvegarde PaperS3 se restaure telle quelle, un coffre CYD s'importe.

- Interface au clavier physique, thème de la CYD, recherche en tapant dans le coffre
- Wi-Fi et Bluetooth coupés au lancement, mémoire verrouillée, console masquée
- Sauvegarde chiffrée sur clé USB

| Écran verrouillé | Coffre | Code 2FA |
|:-:|:-:|:-:|
| ![Écran verrouillé](docs/captures-cardputer-zero/21-verrouille.png) | ![Coffre](docs/captures-cardputer-zero/10-coffre.png) | ![Code 2FA](docs/captures-cardputer-zero/13-code-2fa.png) |

> Rendus du simulateur PC, pas des photos. Programme pas encore testé sur une vraie carte.

Installation (compilation sur la carte), utilisation et sécurité : [`cardputer-zero/README.md`](cardputer-zero/README.md).

## Édition CYD

- Coffre chiffré en AES-256-GCM, clé dérivée du mot de passe maître (PBKDF2)
- Générateur basé sur le générateur aléatoire matériel, avec jauge d'entropie
- Délai croissant après plusieurs mots de passe faux, verrouillage automatique après 2 min
- Sauvegarde et restauration chiffrées sur carte SD (FAT32)
- Interface au thème cyber-sécurité (LovyanGFX)

> Rendus simulés : les écrans sont redessinés à partir du code de `main/main.cpp` (mêmes couleurs, positions et police que sur la carte), avec des données d'exemple. Ce ne sont pas des photos de l'écran.

| Démarrage | Écran verrouillé | Déchiffrement |
|:-:|:-:|:-:|
| ![Démarrage](docs/captures/01-demarrage.png) | ![Écran verrouillé](docs/captures/02-verrouille.png) | ![Déchiffrement](docs/captures/03-dechiffrement.png) |
| **Menu principal** | **Générateur** | **Coffre** |
| ![Menu principal](docs/captures/04-menu.png) | ![Générateur](docs/captures/05-generateur.png) | ![Coffre](docs/captures/06-coffre.png) |
| **Entrée** | **Clavier** | **Anti-force brute** |
| ![Entrée](docs/captures/07-entree.png) | ![Clavier](docs/captures/08-clavier.png) | ![Anti-force brute](docs/captures/09-anti-force-brute.png) |

### Compiler et flasher

Prérequis : ESP-IDF 5.5.

```
idf.py build
idf.py -p COM6 flash
```

Les dépendances (LovyanGFX, littlefs) sont téléchargées automatiquement au premier build.

Si l'écran n'affiche pas les bonnes couleurs, voir les options commentées dans `main/CMakeLists.txt`.

## Licence

Distribué sous licence MIT, voir [LICENSE](LICENSE). Les bibliothèques téléchargées au build (LovyanGFX, M5Unified, M5GFX, libsodium, littlefs, TinyUSB, Mbed TLS) gardent leurs propres licences. Liste de mots des éditions PaperS3 et CardputerZero : *EFF Large Wordlist*, licence CC BY 3.0 US.
