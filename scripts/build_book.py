"""Builds the opening book. Stop it at any time and run the same command to continue.

    python3 scripts/build_book.py runs/book --positions 4000 --nodes 20000000 --jobs 8

Positions are searched in order of how likely good play is to reach them. The most
likely ones are then searched again with --deep-nodes. Scores are passed back from
later positions to earlier ones, and the result goes to analyzer/data/book.json.
Each entry maps a position (without the half move clock) to its moves as
[move, centipawns for White, search depth].
"""
import argparse
import heapq
import json
import math
import pathlib
import threading

from uci import DROP_MOVE, ROOT, Engine

MARGIN = 120  # follow moves that lose at most this much
SCALE = 192  # centipawns to expected score, as in analyzer/app.js


def key(fen):
    f = fen.split()
    return " ".join(f[:4] + f[5:])


class Book:
    def __init__(self, folder):
        folder.mkdir(parents=True, exist_ok=True)
        self.path = folder / "searches.jsonl"
        self.first = {}  # the first search of each position decides what to follow
        self.done = {}  # the longest search gives the score
        if self.path.exists():
            for text in self.path.read_text().splitlines():
                try:
                    entry = json.loads(text)
                except json.JSONDecodeError:
                    continue  # a line cut off when the program was stopped
                self.first.setdefault(entry["key"], entry)
                old = self.done.get(entry["key"])
                if not old or entry["nodes"] >= old["nodes"]:
                    self.done[entry["key"]] = entry
        self.file = self.path.open("a")
        self.file.write("\n")
        self.lock = threading.Condition()
        self.queue = []
        self.seen = {}
        self.busy = 0
        self.count = 0
        self.order = []

    def push(self, weight, moves):
        heapq.heappush(self.queue, (-weight, moves))

    def follow(self, weight, moves, found):
        """Queues the replies worth knowing, each with its share of the weight."""
        best = found[0][1]
        good = [x for x in found if x[1] >= best - MARGIN]
        shares = [math.exp((x[1] - best) / 60) for x in good]
        for x, share in zip(good, shares):
            self.push(weight * share / sum(shares), moves + [x[0]])


def explore(book, args):
    engine = Engine(hash_mb=args.hash)
    while True:
        with book.lock:
            while not book.queue and book.busy and book.count < args.positions:
                book.lock.wait()
            if not book.queue or book.count >= args.positions:
                book.lock.notify_all()
                break
            weight, moves = heapq.heappop(book.queue)
            book.busy += 1
        fen = engine.fen(moves)
        name = key(fen)
        with book.lock:
            entry = book.first.get(name)
            new = name not in book.seen and int(fen.split()[5]) <= DROP_MOVE
            if new:
                book.seen[name] = moves
                book.order.append(name)
                book.count += 1
        if new:
            if not entry:
                found = engine.search(moves, args.nodes, args.moves)
                entry = {"key": name, "line": moves, "nodes": args.nodes, "moves": [x[:3] for x in found]}
                save(book, entry)
        with book.lock:
            if new and entry["moves"]:
                book.follow(-weight, moves, entry["moves"])
            book.busy -= 1
            book.lock.notify_all()
    engine.close()


def deepen(book, names, args):
    engine = Engine(hash_mb=args.hash * 4)
    while True:
        with book.lock:
            if not names:
                break
            name = names.pop(0)
        if book.done[name]["nodes"] >= args.deep_nodes or not book.done[name]["moves"]:
            continue
        found = engine.search(book.seen[name], args.deep_nodes, args.moves)
        save(book, {"key": name, "line": book.seen[name], "nodes": args.deep_nodes, "moves": [x[:3] for x in found]})
    engine.close()


def save(book, entry):
    with book.lock:
        book.first.setdefault(entry["key"], entry)
        book.done[entry["key"]] = entry
        book.file.write(json.dumps(entry) + "\n")
        book.file.flush()
        if len(book.done) % 100 == 0:
            print(len(book.done), "positions searched", flush=True)


def run(target, jobs, *rest):
    failed = []

    def guarded():
        try:
            target(*rest)
        except Exception as error:
            failed.append(error)

    threads = [threading.Thread(target=guarded, daemon=True) for _ in range(jobs)]
    for t in threads:
        t.start()
    while any(t.is_alive() for t in threads) and not failed:
        for t in threads:
            t.join(0.2)
    if failed:
        raise failed[0]


def finish(book):
    """Passes scores back from later positions. Lines before the drop have no cycles,
    because every position carries its move number."""
    engine = Engine()
    names = sorted(book.seen, key=lambda n: -len(book.seen[n]))
    score, result, extra = {}, {}, {}
    for name in names:
        rows = []
        line = book.seen[name]
        for move, value, depth in book.done[name]["moves"]:
            child = key(engine.fen(line + [move]))
            rows.append([move, -score[child] if child in score else value, depth])
        if not rows:
            continue
        # Lines given with --start can use moves outside the best ones.
        known = {r[0] for r in rows}
        rows += [r for r in extra.get(name, []) if r[0] not in known]
        rows.sort(key=lambda r: -r[1])
        score[name] = rows[0][1]
        if line:
            parent = key(engine.fen(line[:-1]))
            extra.setdefault(parent, []).append([line[-1], -score[name], rows[0][2]])
        sign = 1 if len(line) % 2 == 0 else -1
        result[name] = [[m, sign * v, d] for m, v, d in rows]
    engine.close()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("folder", type=pathlib.Path)
    parser.add_argument("--positions", type=int, default=4000)
    parser.add_argument("--nodes", type=int, default=20_000_000)
    parser.add_argument("--deep", type=int, default=300, help="how many positions to search again")
    parser.add_argument("--deep-nodes", type=int, default=200_000_000)
    parser.add_argument("--moves", type=int, default=5)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--hash", type=int, default=128, help="MB for each job")
    parser.add_argument("--start", action="append", default=[], help="a line that must be in the book")
    parser.add_argument("--out", type=pathlib.Path, default=ROOT / "analyzer" / "data" / "book.json")
    args = parser.parse_args()
    book = Book(args.folder)
    book.push(1.0, [])
    for line in args.start:
        moves = line.split()
        for i in range(1, len(moves) + 1):
            book.push(0.5, moves[:i])
    run(explore, args.jobs, book, args)
    run(deepen, args.jobs, book, book.order[: args.deep], args)
    result = finish(book)
    args.out.write_text(json.dumps(result, separators=(",", ":")))
    print(len(result), "positions written to", args.out)


if __name__ == "__main__":
    main()
