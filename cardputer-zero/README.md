# CYD Vault, édition CardputerZero

Version de CYD Vault pour la **M5Stack CardputerZero** : Raspberry Pi CM0 sous Linux, écran couleur 1,9" (320×170), clavier physique de 46 touches, batterie.

Mêmes fonctions et **même format de coffre** que l'édition PaperS3 :

- Coffre chiffré en AES-256-GCM, clé dérivée par **Argon2id** (16 Mio de mémoire, réglé pour environ 3 s de calcul)
- **Codes 2FA (TOTP)** : code en cours, code suivant, temps restant ; tous les codes sur un écran
- Générateur de mots de passe (8 à 64 caractères) et de **phrases de passe** (liste EFF), avec jauge de robustesse
- **200 entrées**, triées, avec **recherche en tapant** le début ou un morceau du nom
- Date et âge de chaque mot de passe, alerte au-delà d'un an
- **Saisie par USB** (expérimental) : la carte tape identifiant, mot de passe ou code 2FA sur le PC
- Sauvegarde chiffrée sur **clé USB**, restauration, **import d'un coffre CYD** (v1) ou d'une sauvegarde PaperS3
- Verrouillage automatique après 2 min sans touche, écran éteint après 1 min verrouillé

> Un mot de passe maître oublié rend le coffre définitivement illisible.

## Captures d'écran

> Rendus du simulateur PC (`./build.sh sim`) : même code de dessin que sur la carte, données d'exemple. Ce ne sont pas des photos de l'écran.

| Démarrage | Écran verrouillé | Menu principal |
|:-:|:-:|:-:|
| ![Démarrage](../docs/captures-cardputer-zero/01-demarrage.png) | ![Écran verrouillé](../docs/captures-cardputer-zero/21-verrouille.png) | ![Menu](../docs/captures-cardputer-zero/05-menu.png) |
| **Générateur** | **Phrase de passe** | **Saisie** |
| ![Générateur](../docs/captures-cardputer-zero/06-generateur.png) | ![Phrase de passe](../docs/captures-cardputer-zero/07-phrase.png) | ![Saisie](../docs/captures-cardputer-zero/08-saisie.png) |
| **Coffre** | **Recherche** | **Entrée** |
| ![Coffre](../docs/captures-cardputer-zero/10-coffre.png) | ![Recherche](../docs/captures-cardputer-zero/15-recherche.png) | ![Entrée](../docs/captures-cardputer-zero/12-entree-visible.png) |
| **Code 2FA** | **Tous les codes 2FA** | **Saisie USB** |
| ![Code 2FA](../docs/captures-cardputer-zero/13-code-2fa.png) | ![Codes 2FA](../docs/captures-cardputer-zero/16-codes-2fa.png) | ![Saisie USB](../docs/captures-cardputer-zero/14-usb.png) |
| **Réglages** | **Date et heure** | **Sauvegarde** |
| ![Réglages](../docs/captures-cardputer-zero/17-reglages.png) | ![Date et heure](../docs/captures-cardputer-zero/18-date-heure.png) | ![Sauvegarde](../docs/captures-cardputer-zero/19-support.png) |

## Installer sur la carte

Sur la CardputerZero, en SSH :

```
sudo apt install g++ git libsodium-dev libmbedtls-dev
git clone https://github.com/houdini1er/cyd-vault.git
cd cyd-vault/cardputer-zero
./build.sh
./install.sh
```

`build.sh` télécharge la bibliothèque graphique M5GFX (version figée) au premier lancement, puis produit `./cyd-vault` (10 à 20 min la première fois sur la carte). `install.sh` copie le programme dans `/usr/local/bin` et **l'ajoute au menu de la carte**.

### Lancer CYD Vault (système gh0st / APPLaunch)

Le lanceur de la carte (gh0st) tient l'écran et le clavier : CYD Vault se lance **depuis son menu**, pas depuis SSH. Lancé depuis SSH pendant que le lanceur tourne, le programme refuse de démarrer (sinon écran noir et clavier bloqué).

1. `./install.sh`, puis ouvrir **CYD Vault** dans le menu de la carte.
2. **Réglages > Apps > CYD Vault : désactiver l'isolation** (mot de passe demandé). Dans l'isolation (bac à sable), le dossier personnel de l'application n'est pas garanti durable : le coffre pourrait être perdu. Sans isolation, le coffre est dans `~/.local/share/cyd-vault/` du compte `pi`.
3. Vérifier une fois : créer le coffre, quitter (**X** sur l'écran verrouillé), rouvrir : le bouton doit indiquer **DEVERROUILLER**.

Lancé par le menu, le programme tourne avec le compte `pi`, sans root : il ne coupe pas le Wi-Fi lui-même (l'écran verrouillé affiche l'état des radios ; les couper dans les réglages de la carte), ne monte pas les clés USB (les monter depuis les réglages de la carte, elles apparaissent alors dans la liste) et ne règle pas l'heure.

Les messages du programme lancé par le menu vont dans le journal : `journalctl --user -n 50`. Pour y voir aussi les codes des touches (diagnostic du clavier) : `touch ~/.local/share/cyd-vault/keydebug`, à supprimer ensuite (les touches tapées y apparaissent, mot de passe compris).

### Sans lanceur (Raspberry Pi OS simple)

`install.sh` installe alors un service de démarrage : `sudo systemctl enable --now cyd-vault` lance CYD Vault à la place de la console.

### Ce que root ajoute (sans lanceur)

Le programme fonctionne en simple utilisateur (groupes `video` et `input`), mais root permet en plus de : couper Wi-Fi et Bluetooth (rfkill), verrouiller la mémoire (aucun secret écrit dans la zone d'échange), monter une clé USB, régler l'horloge et activer le mode clavier USB.

### Où sont les données

| | en root | en utilisateur |
|---|---|---|
| Coffre | `/var/lib/cyd-vault/vault2.bin` | `~/.local/share/cyd-vault/vault2.bin` |
| Réglages, compteur d'essais | `settings.conf` (même dossier) | idem |

Dossier en accès `0700`, fichiers en `0600`. Variable `CYDV_DIR` pour un autre emplacement.

## Utilisation au clavier

| Touche | Action |
|---|---|
| **Fn + F / X** | Monter / descendre dans les menus (écran verrouillé compris) |
| **Fn + Z / C** | Gauche / droite (champs, boutons de choix, longueur du générateur) |
| **Entrée** | Ouvrir, valider |
| **Esc** | Retour, annuler |
| **Tab** | Voir ou masquer le mot de passe pendant la saisie ; changer de mode dans le générateur |
| **Sym + touche** | Symbole imprimé en bleu sur la touche (Sym + T = `+`, Sym + A = `;`...) |

Dans le coffre, taper des lettres filtre la liste (nom ou identifiant). Sur une entrée : **V** voir, **2** code 2FA, **U** saisie USB, **C** changer le mot de passe, **S** supprimer.

Le clavier est **QWERTY** (touches imprimées sur la carte). Les symboles de la couche Sym suivent la table du projet [zeroterm](https://github.com/xnohat/zeroterm) : signalez un symbole faux. Toutes les frappes sont réservées à l'application pendant qu'elle tourne : rien ne s'affiche sur la console cachée derrière.

## Première utilisation

1. **Fuseau horaire** du système, une fois : `sudo timedatectl set-timezone Europe/Paris`. L'heure d'été suit alors le fuseau.
2. **RÉGLAGES > DATE ET HEURE** si l'heure est fausse (la carte n'a pas de réseau pendant l'usage). Les codes 2FA ne s'affichent pas tant que l'heure n'est pas réglée.
3. Créer un coffre (**Entrée** sur l'écran verrouillé), ou en reprendre un (ci-dessous).
4. Faire une sauvegarde sur clé USB (**RÉGLAGES > SAUVEGARDER**, fichier `cydv2.bin`).

### Reprendre un coffre existant

Brancher la clé USB qui porte la sauvegarde sur le port USB-A, puis, sur l'écran verrouillé :

- **R** (restaurer) : sauvegarde `cydv2.bin` de la **PaperS3** ou d'une autre CardputerZero. Même format, même mot de passe maître.
- **I** (importer) : sauvegarde `cydvault.bin` de la **CYD**. Les entrées sont rechiffrées en Argon2id avec le même mot de passe maître.

La clé est montée le temps de l'opération puis démontée : elle peut être retirée dès le message affiché. Sans clé, le programme propose la mémoire interne (`sauvegardes/` dans le dossier des données) : pratique pour garder une copie, mais **ce n'est pas une sauvegarde** si la carte microSD est perdue.

> Une sauvegarde faite sur la CardputerZero utilise 16 Mio de mémoire pour Argon2id : la PaperS3 peut ne pas réussir à l'ouvrir. Le passage PaperS3 → CardputerZero fonctionne toujours.

### Ajouter un code 2FA

Sur le site, choisir l'option du type « impossible de scanner le QR code ? Saisir la clé ». Ouvrir l'entrée, touche **2**, taper la clé (lettres A-Z et chiffres 2-7, espaces ignorés). Codes pris en charge : TOTP SHA-1, 6 chiffres, 30 s.

## Saisie par USB (expérimental)

La carte peut se présenter comme un **clavier USB** (gadget HID de Linux) et taper le texte dans le champ du PC où se trouve le curseur, en **AZERTY français (Windows)**.

Prérequis : le port USB-C du CM0 doit pouvoir fonctionner en mode périphérique. Ajouter à `/boot/firmware/config.txt` puis redémarrer :

```
dtoverlay=dwc2,dr_mode=peripheral
```

> Non vérifié sur la carte : selon le câblage de la CardputerZero, ce réglage peut rendre inutilisable le port USB-A (clé USB, clavier). Sauvegarder `config.txt` avant de le modifier ; en cas de problème, retirer la ligne en mettant la carte microSD dans un PC.

Ensuite : ouvrir l'entrée, **U**, choisir quoi taper, confirmer, brancher le câble au PC, cliquer dans le bon champ pendant le compte à rebours. Le mode clavier est retiré en quittant l'écran USB. La carte ne fait qu'envoyer des frappes ; un PC infecté par un enregistreur de frappes capte le texte, comme si vous le tapiez.

## Sécurité propre à Linux

- **Wi-Fi et Bluetooth coupés** au lancement (rfkill), état affiché sur l'écran verrouillé (`HORS LIGNE` ou `WI-FI / BT ACTIFS` en rouge). Option **RÉGLAGES > RADIOS AU DÉMARRAGE** pour les laisser actifs. **Lancé depuis SSH, le programme ne coupe rien** (la connexion serait perdue). La coupure reste en place après l'arrêt du programme et après un redémarrage : `sudo rfkill unblock all` sur la carte pour retrouver le Wi-Fi.
- Mémoire verrouillée (pas d'écriture des secrets dans la zone d'échange), pas de fichier `core` en cas de plantage, processus non inspectable par un autre utilisateur.
- Clavier réservé à l'application, console masquée pendant l'exécution.
- Image effacée de l'écran et de la mémoire à chaque verrouillage et à l'arrêt (`Ctrl+C`, `systemctl stop`).
- Délai croissant après trois mots de passe faux, conservé après redémarrage.

Limite : le système Linux lui-même (comptes, SSH, mises à jour) reste à votre charge. Un attaquant root sur la carte pendant qu'elle est déverrouillée peut lire la mémoire. Pour un usage au plus sûr : mot de passe du compte `pi` changé, SSH désactivé, Wi-Fi coupé.

## Réglages avancés (variables d'environnement)

| Variable | Rôle |
|---|---|
| `CYDV_FB` | Écran à utiliser (par défaut : `/dev/fb_lcd`, puis le framebuffer dont le nom évoque le ST7789 dans `/proc/fb`, puis `/dev/fb0`) |
| `CYDV_ROTATE` | Rotation 0 à 3 si l'image est tournée |
| `CYDV_KBD` | Clavier à utiliser (par défaut : tous les claviers de `/dev/input`) |
| `CYDV_DIR` | Dossier des données |
| `CYDV_KEEP_CONSOLE` | Ne pas masquer la console |

Sans clavier détecté (essai par SSH), le programme lit le terminal ; l'image reste sur l'écran de la carte.

## Simulateur sur PC

```
./build.sh sim
```

Rejoue un scénario complet (création, ajouts, 2FA, recherche, réglages, verrouillage) et enregistre une capture de chaque écran dans `sim/captures/`. Prérequis : `g++`, `git`, `libsodium-dev`, `libmbedtls-dev`.

## Limites connues

- Programme compilé et simulé sur PC, mais **pas encore testé sur une vraie CardputerZero** : premier lancement à faire depuis SSH pour voir les messages (`sudo cyd-vault`). Les chemins de l'écran et du clavier ont été pris dans la documentation de projets communautaires ; les variables `CYDV_FB`, `CYDV_ROTATE`, `CYDV_KBD` permettent de corriger.
- Pas de son (pas de bip au toucher).
- Liste de mots en anglais (liste EFF), car son usage est libre.

## Licences

Code sous licence MIT, voir [LICENSE](../LICENSE). Liste de mots : *EFF Large Wordlist*, Electronic Frontier Foundation, licence CC BY 3.0 US. Bibliothèques : M5GFX (téléchargée au build), libsodium, Mbed TLS : leurs propres licences.
