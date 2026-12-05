#!/bin/bash
# Compile CYD Vault pour la CardputerZero (a lancer sur la carte, ou sur un PC Linux).
#   ./build.sh        -> ./cyd-vault           (programme de la carte)
#   ./build.sh sim    -> ./sim/cyd-vault-sim   (simulateur, puis captures dans ./sim/captures/)
# Prerequis (Raspberry Pi OS / Debian) :
#   sudo apt install g++ git libsodium-dev libmbedtls-dev
set -e
cd "$(dirname "$0")"
ROOT=$(pwd)
M5GFX=${M5GFX:-$ROOT/.m5gfx}
M5GFX_REV=504242a08f9f0518455596316cd83e92c66aeb10   # version testee
if [ ! -d "$M5GFX" ]; then
  git init -q "$M5GFX"
  git -C "$M5GFX" fetch -q --depth 1 https://github.com/m5stack/M5GFX.git "$M5GFX_REV"
  git -C "$M5GFX" checkout -q FETCH_HEAD
fi
SRC="$M5GFX/src"
OBJ=$ROOT/.obj
mkdir -p "$OBJ"
JOBS=$(nproc 2>/dev/null || echo 2)

# Bibliotheque graphique (dessin en memoire uniquement), compilee une seule fois
FILES=$(ls "$SRC"/lgfx/v1/*.cpp "$SRC"/lgfx/utility/*.c; find "$SRC/lgfx/Fonts" -name '*.c')
for f in $FILES; do
  o=$OBJ/$(basename "$f").o
  [ -f "$o" ] && continue
  echo "$f"
done | xargs -r -P "$JOBS" -I{} sh -c '
  f={}; o='"$OBJ"'/$(basename "$f").o
  case "$f" in
    *.c) gcc -O2 -ffunction-sections -fdata-sections -DLGFX_LINUX_FB -c -I'"$SRC"' "$f" -o "$o" ;;
    *) g++ -std=c++17 -O2 -ffunction-sections -fdata-sections -DLGFX_LINUX_FB -c -I'"$SRC"' "$f" -o "$o" ;;
  esac'

CXXFLAGS="-std=c++17 -O2 -Wall -Wno-unused-function -DLGFX_LINUX_FB -DWORDLIST_PATH=\"$ROOT/../papers3/main/wordlist_eff.txt\""
INC="-Isrc -I../papers3/main -I../main -I$SRC"
LIBS="-Wl,--gc-sections -lsodium -lmbedcrypto -lpthread"

if [ "$1" = "sim" ]; then
  mkdir -p sim
  g++ $CXXFLAGS $INC src/main.cpp src/words.cpp src/platform_sim.cpp "$OBJ"/*.o $LIBS -o sim/cyd-vault-sim
  cd sim && ./cyd-vault-sim
else
  g++ $CXXFLAGS $INC src/main.cpp src/words.cpp src/platform_linux.cpp "$OBJ"/*.o $LIBS -o cyd-vault
  echo "OK : ./cyd-vault"
fi
