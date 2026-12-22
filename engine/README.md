# Trap door chess engine

This is a modified copy of [Stockfish 17.1](https://github.com/official-stockfish/Stockfish/tree/sf_17.1), changed in December 2026. It stays under the GNU General Public License version 3 (see `Copying.txt`). `AUTHORS` lists the Stockfish authors. The Stockfish project does not maintain or endorse this version.

What changed:

- `position.*`: the clock, the ring drop, the king loss rule, promotion at the drop, and a clock term in the hash key.
- `movegen.cpp`: moves stay on b2 to g7 after the drop and pawns promote one rank earlier.
- `search.*`: the drop can end the game, and null move pruning is off for the last plies before it.
- `tdnet.*`: replaces Stockfish's networks with two small ones, 8x8 and 6x6, plus a handwritten fallback.
- `selfplay.*`: self play data, engine matches and random games for the rules check.
- Standard Syzygy tablebases are switched off, because they give wrong answers on a 6x6 board.
