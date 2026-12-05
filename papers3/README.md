# CYD Vault, édition M5PaperS3

Version de CYD Vault pour la **M5Stack PaperS3** : ESP32-S3, écran à encre électronique 4,7" (960×540, 16 niveaux de gris), tactile capacitif, horloge sauvegardée et batterie.

Mêmes principes que la version CYD : coffre chiffré **hors ligne**, Wi-Fi et Bluetooth jamais démarrés, générateur basé sur l'aléa matériel. Le grand écran et le matériel du PaperS3 ajoutent :

- **Argon2id** à la place de PBKDF2 pour la dérivation de la clé : calcul qui exige beaucoup de mémoire (prise dans les 8 Mo de PSRAM), ce qui freine fortement les attaques sur carte graphique. Les paramètres sont réglés à la création du coffre pour environ 3 s de calcul.
- **Codes 2FA (TOTP)** hors ligne grâce à l'horloge sauvegardée : code en cours, code suivant et temps restant.
- **Phrases de passe** Diceware (liste EFF de 7 776 mots, environ 12,9 bits par mot).
- **200 entrées** au lieu de 50, triées par nom, avec accès direct par initiale.
- **Date et âge de chaque mot de passe**, avec un signal au-delà d'un an.
- Clavier AZERTY complet sur une seule page.
- Mots de passe affichés en grands caractères, par groupes de 4.
- Jauge de batterie, bip discret au toucher, extinction automatique.

## Captures d'écran

> Rendus du simulateur PC (`sim/`) : même code de dessin que sur la carte, données d'exemple. Ce ne sont pas des photos de l'écran.

| Démarrage | Écran verrouillé | Menu principal |
|:-:|:-:|:-:|
| ![Démarrage](../docs/captures-papers3/01-demarrage.png) | ![Écran verrouillé](../docs/captures-papers3/02-verrouille.png) | ![Menu](../docs/captures-papers3/03-menu-rempli.png) |
| **Générateur** | **Phrase de passe** | **Clavier** |
| ![Générateur](../docs/captures-papers3/04-generateur.png) | ![Phrase de passe](../docs/captures-papers3/05-phrase.png) | ![Clavier](../docs/captures-papers3/06-clavier.png) |
| **Coffre** | **Entrée** | **Code 2FA** |
| ![Coffre](../docs/captures-papers3/07-coffre.png) | ![Entrée](../docs/captures-papers3/08-entree-visible.png) | ![Code 2FA](../docs/captures-papers3/09-code-2fa.png) |
| **Tous les codes 2FA** | **Réglages** | **Date et heure** |
| ![Codes 2FA](../docs/captures-papers3/10-codes-2fa.png) | ![Réglages](../docs/captures-papers3/11-reglages.png) | ![Date et heure](../docs/captures-papers3/12-date-heure.png) |
| **Saisie USB** | | |
| ![Saisie USB](../docs/captures-papers3/13-saisie-usb.png) | | |

## Compiler et flasher

Prérequis : ESP-IDF 5.5.

```
cd papers3
idf.py set-target esp32s3
idf.py build
idf.py -p COM7 flash
```

Les dépendances (M5Unified/M5GFX, libsodium, littlefs) sont téléchargées automatiquement au premier build. Le port COM dépend du PC.

Le PaperS3 a sa propre table de partitions : flasher ce firmware **efface le coffre de la carte si elle portait autre chose**. Rien n'est partagé avec la version CYD.

## Première utilisation

1. **REGLAGES > DATE ET HEURE** : saisir l'heure locale. L'horloge de la carte stocke l'heure UTC et passe seule à l'heure d'été européenne (option activée par défaut, fuseau UTC+1 pour la France). Les codes 2FA ne s'affichent pas tant que l'heure n'est pas réglée.
2. Créer un coffre, ou importer celui de la CYD (ci-dessous).
3. Si les touches répondent mal ou à côté : **REGLAGES > CALIBRER LE TACTILE** (9 cibles à toucher en leur centre, puis écran de test : la croix doit tomber sous le doigt).
4. Faire une sauvegarde SD (**REGLAGES > SAUVEGARDER SUR SD**, fichier `/cydv2.bin`).

### Reprendre le coffre de la CYD

1. Sur la CYD : **REGLAGES > SAUVEGARDER SUR SD** (fichier `/cydvault.bin`).
2. Mettre la carte SD dans le PaperS3, puis **IMPORTER CYD v1** (écran verrouillé ou réglages).
3. Saisir le mot de passe maître de la CYD : les entrées sont rechiffrées en Argon2id avec **le même mot de passe maître**.

> L'import remplace le coffre du PaperS3. La CYD ne sait pas lire un coffre PaperS3 (`/cydv2.bin`) : le passage se fait dans un seul sens.

### Ajouter un code 2FA

Sur le site, choisir l'activation de la double authentification, puis l'option du type « impossible de scanner le QR code ? Saisir la clé ». Ouvrir l'entrée dans le coffre, toucher **2FA** et taper la clé (lettres A-Z et chiffres 2-7, espaces ignorés). Le code s'affiche aussitôt : le saisir sur le site pour valider.

Codes pris en charge : TOTP SHA-1, 6 chiffres, 30 s. C'est le réglage de la grande majorité des sites.

> Garder les codes 2FA dans le même coffre que les mots de passe est pratique, mais un attaquant qui obtient le mot de passe maître obtient alors les deux. Pour les comptes les plus sensibles (banque, messagerie principale), gardez aussi les codes de secours fournis par le site.

### Saisie par USB (la carte tape à votre place)

Branchée au PC, la carte peut se présenter comme un **clavier USB** et taper elle-même le texte dans le champ où se trouve le curseur.

1. Ouvrir l'entrée, toucher **USB**, puis choisir : mot de passe, identifiant, identifiant + Tab + mot de passe (remplit un formulaire de connexion), ou code 2FA. Option : touche Entrée à la fin.
2. Confirmer le passage en mode clavier, brancher le câble si ce n'est pas fait.
3. Pendant le compte à rebours de 3 s, cliquer dans le bon champ du PC.
4. **TERMINER** : la carte redémarre (et se reverrouille) pour rendre au port USB son rôle normal (console, flash).

Disposition prévue : **AZERTY français (Windows)**. Si « Verr. Maj » est actif sur le PC, la carte le signale et n'envoie rien. La carte ne fait qu'envoyer des frappes : elle ne reçoit rien du PC. En revanche, un PC infecté par un enregistreur de frappes capte le texte, comme si vous le tapiez vous-même.

## Sécurité propre à l'encre électronique

L'encre garde l'image **sans courant** : un écran resté affiché reste lisible même batterie vide. D'où :

- Effacement complet (noir puis blanc) à chaque verrouillage, manuel ou automatique (2 min sans toucher).
- Effacement de l'écran au démarrage.
- Extinction après 1 min sur l'écran verrouillé, qui n'affiche alors rien de sensible : coupure matérielle de l'alimentation (quelques µA), rallumage par le bouton marche.
- Processeur ramené à 80 MHz pendant l'attente d'un appui, 240 MHz pour les calculs et le rafraîchissement de l'encre.

Le délai croissant après trois mots de passe faux est conservé, comme sur la CYD.

## Format du coffre (v2)

En-tête en clair mais authentifié (`CYDV`, version 2, Argon2id, sel, passes, mémoire, IV), puis AES-256-GCM sur un bloc de taille fixe (200 entrées) : le fichier ne révèle pas le nombre d'entrées. Détails dans `main/vault2.h`.

## Tests sur PC

Sans la carte, deux outils vérifient le code :

- `test/host_test.cpp` : codes TOTP (vecteurs officiels de la RFC 6238), décodage Base32, calendrier et heure d'été, chiffrement v2, refus d'un fichier altéré, import v1, table du clavier AZERTY.
  ```
  cd papers3/test
  g++ -std=c++17 -I../main -I../../main host_test.cpp -lsodium -lmbedcrypto -o host_test && ./host_test
  ```
- `sim/build_sim.sh` : simulateur qui rejoue un scénario complet (création, ajouts, 2FA, réglages, verrouillage) et enregistre une capture de chaque écran dans `sim/captures/`. Prérequis : `libsodium-dev`, `libmbedtls-dev`, `libsdl2-dev`.

## Limites connues

- Firmware compilé et simulé, mais **pas encore testé sur une vraie carte** : premier flash à surveiller avec `idf.py monitor`.
- Chaque rafraîchissement de l'encre prend environ 0,3 à 1 s. Le clavier utilise le mode le plus rapide ; un rafraîchissement complet est fait régulièrement pour effacer les traces.
- La liste de mots est en anglais (liste EFF), car son usage est libre.

## Licences

Code sous licence MIT, voir [LICENSE](../LICENSE). Liste de mots : *EFF Large Wordlist*, Electronic Frontier Foundation, licence CC BY 3.0 US. Bibliothèques téléchargées au build (M5Unified, M5GFX, libsodium, littlefs) : leurs propres licences.
