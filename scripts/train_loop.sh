#!/usr/bin/env bash
# Self play reinforcement loop.
# Usage: scripts/train_loop.sh <first gen> <last gen> <positions per process> <nodes per move>
# Each generation plays games with the best network, trains on the last four
# generations, and keeps the new network only if it scores at least 51%.
set -euo pipefail
cd "$(dirname "$0")/.."
ENGINE=$PWD/engine/src/stockfish
JOBS=${JOBS:-$(nproc)}
OUT=${OUT:-$PWD/runs}
mkdir -p "$OUT"
[ -x /tmp/tdtrain ] || g++ -O3 -march=native -ffast-math -fopenmp-simd -o /tmp/tdtrain trainer/train.cpp -lpthread
[ -f "$OUT/best" ] || echo none >"$OUT/best"

for g in $(seq "$1" "$2"); do
    best=$(cat "$OUT/best")
    for s in $(seq "$JOBS"); do
        "$ENGINE" selfplay "$OUT/g${g}_$s.bin" "$3" "$4" $((g * 100 + s)) "$best" >"$OUT/g${g}_$s.log" &
    done
    wait
    files=()
    for k in $(seq $((g > 3 ? g - 3 : 0)) "$g"); do
        for f in "$OUT/g${k}_"*.bin; do [ -f "$f" ] && files+=("$f"); done
    done
    /tmp/tdtrain "$OUT/g$g.net" 14 0.001 0.7 - "${files[@]}" >"$OUT/train_$g.log"
    for s in $(seq "$JOBS"); do
        "$ENGINE" match "$OUT/g$g.net" "$best" 50 3000 $((g * 10 + s)) | tail -1 >"$OUT/match_${g}_$s" &
    done
    wait
    score=$(cat "$OUT/match_${g}_"* | awk '{w+=$3;d+=$5;l+=$7} END {printf "%d", 1000*(w+d/2)/(w+d+l)}')
    echo "generation $g against $best: $score per 1000" | tee -a "$OUT/loop.log"
    if [ "$score" -ge 510 ]; then echo "$OUT/g$g.net" >"$OUT/best"; fi
done
