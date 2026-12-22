#!/usr/bin/env bash
# Self play reinforcement loop for macOS and Linux.
#
# Usage: scripts/train_loop.sh <first generation> <last generation>
#
# Each generation plays games with the best network, trains a new network on the
# newest KEEP generations, and accepts it if it scores at least 51% in a match.
# Run the same command again after a stop: finished shards, training progress
# and match results are kept. To stop it, kill the process in runs/lock/pid.
#
# Options through the environment:
#   POSITIONS (100000000)  positions per generation
#   SHARD (1000000)        positions per file, the most work a worker can lose
#   NODES (1000)           search nodes per self play move
#   PASSES (6)             training passes over the data
#   PAIRS (2000)           game pairs in the match, PAIRS_PER_JOB (50) at a time
#   JOBS                   processes at once, default: the fast cores
#   KEEP (2)               generations of data kept, older ones are deleted
#   MIN_FREE_GB (6)        stop before free disk space falls below this
#   OUT (runs)             output folder
#   START (networks/trapdoor.net)  the first best network, or none
#
# Written for bash 3.2, which is what macOS ships.
set -euo pipefail
cd "$(dirname "$0")/.."

if [ $# -ne 2 ]; then
    echo "usage: $0 <first generation> <last generation>" >&2
    exit 2
fi

cores() {
    sysctl -n hw.perflevel0.physicalcpu 2>/dev/null || nproc 2>/dev/null || sysctl -n hw.ncpu
}

POSITIONS=${POSITIONS:-100000000}
SHARD=${SHARD:-1000000}
NODES=${NODES:-1000}
PASSES=${PASSES:-6}
PAIRS=${PAIRS:-2000}
PAIRS_PER_JOB=${PAIRS_PER_JOB:-50}
JOBS=${JOBS:-$(cores)}
KEEP=${KEEP:-2}
MIN_FREE_GB=${MIN_FREE_GB:-6}
START=${START:-$PWD/networks/trapdoor.net}
OUT=${OUT:-$PWD/runs}
ENGINE=$PWD/engine/src/stockfish
TRAINER=$OUT/train
SHARDS=$(((POSITIONS + SHARD - 1) / SHARD))
MATCHES=$(((PAIRS + PAIRS_PER_JOB - 1) / PAIRS_PER_JOB))

[ -x "$ENGINE" ] || { echo "build the engine first, see README.md" >&2; exit 1; }
[ "$SHARDS" -ge 2 ] || { echo "POSITIONS must fill at least two shards" >&2; exit 1; }
mkdir -p "$OUT"

# One loop per output folder
if ! mkdir "$OUT/lock" 2>/dev/null; then
    if kill -0 "$(cat "$OUT/lock/pid" 2>/dev/null)" 2>/dev/null; then
        echo "already running as process $(cat "$OUT/lock/pid")" >&2
        exit 1
    fi
fi
echo $$ >"$OUT/lock/pid"

pids=""
cleanup() {
    trap - EXIT INT TERM
    for p in $pids; do kill "$p" 2>/dev/null || true; done
    wait || true
    rm -rf "$OUT/lock"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

log() { echo "$(date '+%Y-%m-%d %H:%M:%S') $*" | tee -a "$OUT/loop.log"; }

enough_space() {
    [ "$(df -Pk "$OUT" | awk 'NR == 2 {print int($4 / 1048576)}')" -ge "$MIN_FREE_GB" ]
}

# Runs a command so that stopping this shell also stops the command
child=""
run() {
    "$@" &
    child=$!
    wait "$child"
}

# play_shard <generation> <index> <best network>
play_shard() {
    local file=$OUT/g$1_$2.bin
    [ -f "$file" ] && return 0
    if ! enough_space; then
        echo "less than $MIN_FREE_GB GB of disk space left" >&2
        return 1
    fi
    run "$ENGINE" selfplay "$file.$$.tmp" "$SHARD" "$NODES" $(($1 * 100000 + $2)) "$3" \
        >"$OUT/selfplay_$1.$2.log" || return 1
    mv "$file.$$.tmp" "$file"
    rm -f "$OUT/selfplay_$1.$2.log"
}

# play_match <generation> <index> <best network>
play_match() {
    local file=$OUT/match_$1_$2
    [ -f "$file" ] && return 0
    run "$ENGINE" match "$OUT/g$1.net" "$3" "$PAIRS_PER_JOB" 3000 $(($1 * 100000 + $2)) \
        >"$file.$$.tmp" || return 1
    grep -q '^match W' "$file.$$.tmp" || return 1
    mv "$file.$$.tmp" "$file"
}

# parallel <function> <generation> <count> <best network>
# Worker j takes items j, j + JOBS, j + 2 JOBS and so on.
parallel() {
    local j p failed=0
    pids=""
    for ((j = 0; j < JOBS; j++)); do
        (
            trap - EXIT
            trap '[ -z "$child" ] || kill "$child" 2>/dev/null; exit 143' INT TERM
            for ((i = j; i < $3; i += JOBS)); do "$1" "$2" "$i" "$4" || exit 1; done
        ) &
        pids="$pids $!"
    done
    for p in $pids; do wait "$p" || failed=1; done
    pids=""
    return $failed
}

rm -f "$OUT"/g*.tmp "$OUT"/match_*.tmp
if [ ! -x "$TRAINER" ] || [ trainer/train.cpp -nt "$TRAINER" ]; then
    ${CXX:-c++} -std=c++17 -O3 -march=native -ffast-math -o "$TRAINER" trainer/train.cpp -lpthread
fi
[ -f "$OUT/best" ] || echo "$START" >"$OUT/best"

for ((g = $1; g <= $2; g++)); do
    [ -f "$OUT/g$g.done" ] && continue
    best=$(cat "$OUT/best")

    # Only this loop's own shards of generations that left the window
    for f in "$OUT"/g*_*.bin; do
        [ -f "$f" ] || continue
        k=${f##*/g}
        k=${k%%_*}
        case $k in '' | *[!0-9]*) continue ;; esac
        if [ "$k" -le $((g - KEEP)) ]; then rm -f "$f"; fi
    done

    if [ ! -f "$OUT/g$g.net" ]; then
        log "generation $g: self play, $SHARDS files of $SHARD positions, $JOBS processes"
        parallel play_shard "$g" "$SHARDS" "$best" || { log "generation $g: self play stopped"; exit 1; }

        # The last file of the newest generation is held out for validation
        files=()
        for ((k = g - KEEP + 1; k <= g; k++)); do
            for ((i = 0; i < SHARDS; i++)); do
                if [ "$k" -eq "$g" ] && [ "$i" -eq $((SHARDS - 1)) ]; then continue; fi
                if [ -f "$OUT/g${k}_$i.bin" ]; then files+=("$OUT/g${k}_$i.bin"); fi
            done
        done
        log "generation $g: training on ${#files[@]} files"
        THREADS=${THREADS:-$JOBS} "$TRAINER" "$OUT/g$g.part" "$PASSES" \
            "$OUT/g${g}_$((SHARDS - 1)).bin" "${files[@]}" >>"$OUT/train_$g.log" &
        pids=$!
        wait "$pids" || { log "generation $g: training stopped"; exit 1; }
        pids=""
        mv "$OUT/g$g.part" "$OUT/g$g.net"
    fi

    log "generation $g: match against $best"
    parallel play_match "$g" "$MATCHES" "$best" || { log "generation $g: match stopped"; exit 1; }
    result=$(cat "$OUT/match_${g}_"* | awk '/^match W/ {w += $3; d += $5; l += $7}
        END {printf "%d %d %d %d", 1000 * (w + d / 2) / (w + d + l), w, d, l}')
    set -- "$1" "$2" $result
    log "generation $g: $3 per 1000 (won $4, drew $5, lost $6)"
    if [ "$3" -ge 510 ]; then
        echo "$OUT/g$g.net" >"$OUT/best.tmp"
        mv "$OUT/best.tmp" "$OUT/best"
        log "generation $g: accepted"
    else
        log "generation $g: rejected, $best stays"
    fi
    touch "$OUT/g$g.done"
done
