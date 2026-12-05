# Journal des modifications

Toutes les modifications notables de CYD Vault sont listées ici.

Le format suit [Keep a Changelog](https://keepachangelog.com/fr/1.1.0/) et le projet respecte le [versionnage sémantique](https://semver.org/lang/fr/).

## [Non publié]

### Ajouté
- Édition CardputerZero (dossier `cardputer-zero/`) : programme Linux pour la M5Stack CardputerZero (Raspberry Pi CM0, écran 320×170, clavier physique). Même format de coffre que la PaperS3 (Argon2id, ici 16 Mio, + AES-256-GCM, 200 entrées), codes 2FA, générateur et phrases de passe, recherche au clavier dans le coffre, sauvegarde et restauration sur clé USB, import d'un coffre CYD v1, saisie USB expérimentale (gadget HID), Wi-Fi et Bluetooth coupés au lancement, mémoire verrouillée, verrouillage automatique.
- Simulateur PC de l'édition CardputerZero et ses captures d'écran (`docs/captures-cardputer-zero/`).

## [2.0.0] - 2026-12-03

Nouvelle édition pour la M5Stack PaperS3. Le firmware de la CYD est identique à la v1.0.1.

### Ajouté
- Ce fichier CHANGELOG.
- Édition M5PaperS3 (dossier `papers3/`) : interface 960×540 pour encre électronique, coffre v2 (Argon2id + AES-256-GCM, 200 entrées), codes 2FA TOTP, phrases de passe Diceware, date et âge des mots de passe, accès par initiale, horloge sauvegardée, jauge de batterie, bip, extinction automatique, effacement de l'écran au verrouillage, import d'un coffre CYD v1.
- Édition M5PaperS3 : saisie par USB (la carte se présente comme un clavier AZERTY et tape identifiant, mot de passe ou code 2FA), calibration du tactile à 9 cibles, processeur à 80 MHz en attente, extinction après 1 min verrouillée.
- Tests sur PC (TOTP, calendrier, format du coffre) et simulateur produisant les captures de l'édition PaperS3.

## [1.0.1] - 2026-11-30

### Ajouté
- Licence MIT (fichier `LICENSE`).
- README : badges de release et de licence, section Licence.

Le code et le firmware sont identiques à la v1.0.0.

## [1.0.0] - 2026-11-30

Première version publique.

### Ajouté
- Coffre de mots de passe chiffré en AES-256-GCM, clé dérivée du mot de passe maître par PBKDF2-HMAC-SHA256.
- Fonctionnement entièrement hors ligne : Wi-Fi et Bluetooth jamais démarrés.
- Générateur de mots de passe basé sur le générateur aléatoire matériel : longueur de 8 à 64 caractères, choix des familles de caractères, option sans caractères ambigus (O0 Il1), jauge d'entropie.
- Délai croissant après trois mots de passe faux, conservé après redémarrage.
- Verrouillage automatique après 2 minutes sans toucher l'écran.
- Sauvegarde et restauration chiffrées sur carte SD (FAT32).
- Changement du mot de passe maître et recalibrage du tactile.
- Interface au thème cyber-sécurité : boutons à coins coupés, effet d'appui, mots de passe colorés par famille de caractères.
- Firmware compilé joint à la release : image complète (`0x0`) et application seule (`0x10000`).

[Non publié]: https://github.com/houdini1er/cyd-vault/compare/v2.0.0...HEAD
[2.0.0]: https://github.com/houdini1er/cyd-vault/compare/v1.0.1...v2.0.0
[1.0.1]: https://github.com/houdini1er/cyd-vault/compare/v1.0.0...v1.0.1
[1.0.0]: https://github.com/houdini1er/cyd-vault/releases/tag/v1.0.0
