# Journal des modifications

Toutes les modifications notables de CYD Vault sont listées ici.

Le format suit [Keep a Changelog](https://keepachangelog.com/fr/1.1.0/) et le projet respecte le [versionnage sémantique](https://semver.org/lang/fr/).

## [Non publié]

### Ajouté
- Ce fichier CHANGELOG.
- Modification d'une entrée (nom, identifiant, mot de passe au clavier, ou nouveau mot de passe généré). Annuler laisse l'entrée inchangée.
- Affichage du mot de passe en QR code, pour le scanner avec un téléphone. Toucher l'écran le referme.

### Modifié
- Polices vectorielles DejaVu à la place de la police 6×8 agrandie. Mots de passe et saisie en FreeMono gras, un caractère par case (22 par ligne).
- Écran d'une entrée : boutons RETOUR, VOIR, QR, MODIF., SUPPR.
- Générateur : le bouton NOUVEAU devient AUTRE.
- README : captures refaites avec les nouvelles polices, plus QR code, Modifier et Réglages.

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

[Non publié]: https://github.com/houdini1er/cyd-vault/compare/v1.0.1...HEAD
[1.0.1]: https://github.com/houdini1er/cyd-vault/compare/v1.0.0...v1.0.1
[1.0.0]: https://github.com/houdini1er/cyd-vault/releases/tag/v1.0.0
