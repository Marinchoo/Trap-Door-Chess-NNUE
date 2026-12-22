# Trap-Door-Chess-NNUE
This repository contains my implementation of a Trap Door Chess NNUE.

Trap door chess is normal chess until Black's 12th move. Then ranks 1 and 8 and files a and h drop away with every piece on them, and the game goes on from b2 to g7. A king caught on the outer ring loses.

## Build and play

```bash
cd engine/src
make -j build ARCH=native
./stockfish
```

The engine speaks UCI, so it works in any chess interface that lets you play freely. Give it the moves from the start position, or a FEN with the right move number. From move 13 on, it treats the FEN as a board after the drop.

It loads `networks/trapdoor.net` by default. Use `setoption name EvalFile value <file>` for another network, or `none` for the handwritten evaluation.

## What is here

| Folder | Contents |
| --- | --- |
| `engine` | Stockfish 17.1 with the trap door rules and two small networks |
| `trainer` | CPU trainer for the networks, no libraries needed |
| `networks` | The current best network |
| `tests` | A second, independent version of the rules and a program that compares the two |
| `scripts` | The self play training loop |

## Check the rules

```bash
g++ -O2 -o tests/check_rules tests/check_rules.cpp
engine/src/stockfish randomgames 1000 1 | tests/check_rules
```

## Train

```bash
scripts/train_loop.sh 0 5 650000 1000
```

This runs generations 0 to 5 with 650,000 positions per CPU core and 1,000 nodes per move. No GPU is needed.

## Rules that are assumed

Chess.com publishes the drop and the king rule. The project owner supplied promotion at the drop for White. The rest are assumptions:

- A pawn on the new last rank when the ring drops becomes a queen, for Black as well as White.
- If that new queen attacks the king of the side that just moved, that side loses.
- Both kings on the ring at the drop is a draw.
- Mate or stalemate on Black's 12th move ends the game before the drop.
- The 50 move count and repetition restart at the drop.

## Licence

`engine` is a modified copy of Stockfish and is under GPL version 3, see `engine/Copying.txt`. Anything that includes the engine must follow the GPL. The other folders are under the MIT licence in `LICENSE`.
