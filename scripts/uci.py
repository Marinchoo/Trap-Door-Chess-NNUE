"""A small driver for the engine, one search thread per process."""
import pathlib
import subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
DROP_MOVE = 12


class Engine:
    def __init__(self, path=None, network=None, hash_mb=64):
        path = path or ROOT / "engine" / "src" / "stockfish"
        network = network or ROOT / "networks" / "trapdoor.net"
        self.process = subprocess.Popen(
            [str(path)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1
        )
        self.options = {}
        self.option("EvalFile", network)
        self.option("Hash", hash_mb)

    def send(self, text):
        self.process.stdin.write(text + "\n")

    def option(self, name, value):
        if self.options.get(name) != value:
            self.options[name] = value
            self.send(f"setoption name {name} value {value}")

    def lines(self, last):
        for line in self.process.stdout:
            yield line.rstrip()
            if line.startswith(last):
                return
        raise RuntimeError("the engine stopped")

    def fen(self, moves):
        """The position after the moves, written by the engine."""
        self.send("position startpos moves " + " ".join(moves))
        self.send("d")
        self.send("isready")
        found = [x for x in self.lines("readyok") if x.startswith("Fen: ")]
        return found[0][5:]

    def search(self, moves, nodes, count=1):
        """Best moves first, as (move, centipawns for the side to move, depth, line).

        A forced win in n moves scores 32000 - n. An empty list means the game is over,
        and self.lost says whether the side to move lost it.
        """
        self.option("MultiPV", count)
        self.send("position startpos moves " + " ".join(moves))
        self.send(f"go nodes {nodes}")
        found = {}
        self.lost = False
        for line in self.lines("bestmove"):
            words = line.split()
            if line.startswith("info depth 0"):
                self.lost = "mate" in words
            if "multipv" not in words or "bound" in line:
                continue
            at = words.index("score")
            value = int(words[at + 2])
            if words[at + 1] == "mate":
                value = 32000 - value if value > 0 else -32000 - value
            pv = words[words.index("pv") + 1 :]
            rank = int(words[words.index("multipv") + 1])
            depth = int(words[2])
            found.setdefault(depth, {})[rank] = (pv[0], value, depth, pv)
        if not found:
            return []
        # The last depth can be cut off half way, so use the last complete one.
        best = {d: {x[0]: x for x in ranks.values()} for d, ranks in found.items()}
        full = max(best, key=lambda d: (len(best[d]), d))
        return sorted(best[full].values(), key=lambda x: -x[1])

    def new_game(self):
        self.send("ucinewgame")

    def close(self):
        self.send("quit")
        self.process.wait()
