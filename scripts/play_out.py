"""Plays games from an opening line, to check that a judgement about it holds.

    python3 scripts/play_out.py "e2e4 e7e5 g1f3" --games 200 --nodes 50000 --jobs 4

The first moves are picked at random among those within --margin of the best, so the
games differ. After that both sides play the engine's best move.
"""
import argparse
import collections
import concurrent.futures
import random

from uci import Engine


def play(engine, line, seed, args):
    pick = random.Random(seed)
    engine.new_game()
    moves = list(line)
    for ply in range(300):
        free = ply < args.random_plies
        found = engine.search(moves, args.nodes, 4 if free else 1)
        white = len(moves) % 2 == 0
        if not found:
            return ("0-1" if white else "1-0") if engine.lost else "1/2-1/2"
        score = found[0][1]
        if abs(score) > 30000:
            return "1-0" if (score > 0) == white else "0-1"
        good = [x for x in found if x[1] >= score - args.margin]
        moves.append(pick.choice(good)[0] if free else found[0][0])
    return "1/2-1/2"


def batch(line, seeds, args):
    engine = Engine(hash_mb=32)
    results = [play(engine, line, seed, args) for seed in seeds]
    engine.close()
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("moves", help="the line in engine notation")
    parser.add_argument("--games", type=int, default=200)
    parser.add_argument("--nodes", type=int, default=50000)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--random-plies", type=int, default=6)
    parser.add_argument("--margin", type=int, default=100, help="in centipawns")
    args = parser.parse_args()
    line = args.moves.split()
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        parts = pool.map(lambda j: batch(line, range(j, args.games, args.jobs), args), range(args.jobs))
        total = collections.Counter(r for part in parts for r in part)
    print(f"white {total['1-0']} draws {total['1/2-1/2']} black {total['0-1']}  {args.moves}")


if __name__ == "__main__":
    main()
