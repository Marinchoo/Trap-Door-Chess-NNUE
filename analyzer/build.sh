#!/usr/bin/env bash
# Builds analyzer/trapdoor-analyzer.html, one file that needs no server.
# Needs em++ from Emscripten (https://emscripten.org) and python3.
set -euo pipefail
cd "$(dirname "$0")"
SRC=../engine/src
TMP=${TMP_DIR:-$(mktemp -d)}
mkdir -p "$TMP/syzygy"
FILES="benchmark bitboard evaluate misc movegen movepick position search thread timeman tt uci
ucioption tune syzygy/tbprobe tdnet selfplay engine score memory wasm"
FLAGS="-std=c++17 -O3 -DNDEBUG -DIS_64BIT -DUSE_POPCNT -DTD_SINGLE_THREAD -msimd128 -fno-exceptions"
echo "$FILES" | tr ' ' '\n' | xargs -P 4 -I{} em++ $FLAGS -c "$SRC/{}.cpp" -o "$TMP/{}.o"
OBJECTS=$(for f in $FILES; do echo "$TMP/$f.o"; done)
em++ -O3 -msimd128 $OBJECTS -o "$TMP/engine.js" \
    -sENVIRONMENT=web,worker,node -sMODULARIZE -sEXPORT_NAME=TrapDoor -sSINGLE_FILE \
    -sSTACK_SIZE=8MB -sINITIAL_MEMORY=64MB -sALLOW_MEMORY_GROWTH -sFORCE_FILESYSTEM \
    -sEXPORTED_RUNTIME_METHODS=ccall,FS -sEXPORTED_FUNCTIONS=_td_init,_td_command,_td_game
python3 bundle.py "$TMP/engine.js"
