# Networks

`trapdoor.net` is generation 7 of the self play loop. All matches used fixed nodes per move and played each opening twice with colours swapped.

| Match | Games | Score | Elo gain (95% range) |
| --- | --- | --- | --- |
| Generation 7 against generation 6 | 4,000 | 53.9% | 27 (18 to 36) |
| Generation 7 against generation 5 | 4,000 | 64.4% | 103 (94 to 113) |
| Generation 6 against generation 5 | 4,000 | 61.9% | 84 (75 to 93) |
| Generation 5 against the handwritten evaluation | 800 | 95.4% | 528 (482 to 590) |
| Generation 5 against generation 0 | 2,000 | 83.0% | 275 (257 to 294) |
| Generation 5 against generation 4 | 4,000 | 52.9% | 20 (11 to 29) |

All self play used 1,000 nodes per move. Generations 6 and 7 each used 100 million new positions, and generations 1 to 5 each used 2.6 million. Generation 0 learned from 2.2 million positions scored by the handwritten evaluation.
