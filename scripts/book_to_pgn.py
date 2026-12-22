"""Writes the opening book as a PGN with variations. Needs: pip install "chess>=2.0"

    python3 scripts/book_to_pgn.py opening-book.pgn

Scores are in pawns for White. A position that can be reached in two ways is
expanded once.
"""
import json
import sys

import chess
import chess.pgn

from uci import ROOT


def key(board):
    f = board.fen(en_passant="legal").split()
    return " ".join(f[:4] + f[5:])


def add(node, book, seen):
    board = node.board()
    name = key(board)
    if name in seen or name not in book:
        return
    seen.add(name)
    for move, score, _ in book[name]:
        child = node.add_variation(chess.Move.from_uci(move))
        child.comments = [f"{score / 100:+.1f}"]
        add(child, book, seen)


def main():
    sys.setrecursionlimit(10000)
    book = json.loads((ROOT / "analyzer" / "data" / "book.json").read_text())
    game = chess.pgn.Game()
    game.headers.clear()
    game.headers.update({"Event": "Trap door chess opening book", "Result": "*"})
    seen = set()
    add(game, book, seen)
    with open(sys.argv[1], "w") as out:
        print(game, file=out)
    print(len(seen), "of", len(book), "positions written")


if __name__ == "__main__":
    main()
