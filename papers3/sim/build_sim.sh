#!/bin/bash
# Compile et lance le simulateur PC, qui produit les captures dans papers3/sim/captures/.
# Prerequis (Debian/Ubuntu) : sudo apt install g++ git libsodium-dev libmbedtls-dev libsdl2-dev
set -e
cd "$(dirname "$0")"
M5GFX=${M5GFX:-.m5gfx}
[ -d "$M5GFX" ] || git clone --depth 1 https://github.com/m5stack/M5GFX.git "$M5GFX"
SRC="$M5GFX/src"
mkdir -p .obj
for f in "$SRC"/lgfx/v1/*.cpp "$SRC"/lgfx/utility/*.c $(find "$SRC/lgfx/Fonts" -name '*.c'); do
  o=.obj/$(basename "$f").o
  [ -f "$o" ] && continue
  case "$f" in
    *.c) gcc -O1 -c -I"$SRC" "$f" -o "$o" ;;
    *) g++ -std=c++17 -O1 -c -I"$SRC" "$f" -o "$o" ;;
  esac
done
g++ -std=c++17 -O1 -DPAPER_SIM -I. -I../main -I../../main -I"$SRC" ../main/main.cpp sim.cpp .obj/*.o \
  -lsodium -lmbedcrypto -lSDL2 -lpthread -o paper_sim
./paper_sim
