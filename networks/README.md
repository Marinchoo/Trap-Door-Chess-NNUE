# Networks

`trapdoor.net` is generation 5 of the self play loop. All matches used fixed nodes per move and played each opening twice with colours swapped.

| Match | Games | Score | Elo gain (95% range) |
| --- | --- | --- | --- |
| Generation 5 against the handwritten evaluation | 800 | 95.4% | 528 (482 to 590) |
| Generation 5 against generation 0 | 2,000 | 83.0% | 275 (257 to 294) |
| Generation 5 against generation 4 | 4,000 | 52.9% | 20 (11 to 29) |

Each generation used 2.6 million new positions at 1,000 nodes per move. Generation 0 learned from 2.2 million positions scored by the handwritten evaluation.
