# Networks

`trapdoor.net` is generation 6 of the self play loop. All matches used fixed nodes per move and played each opening twice with colours swapped.

| Match | Games | Score | Elo gain (95% range) |
| --- | --- | --- | --- |
| Generation 6 against generation 5 | 4,000 | 61.9% | 84 (75 to 93) |
| Generation 5 against the handwritten evaluation | 800 | 95.4% | 528 (482 to 590) |
| Generation 5 against generation 0 | 2,000 | 83.0% | 275 (257 to 294) |
| Generation 5 against generation 4 | 4,000 | 52.9% | 20 (11 to 29) |

Generation 6 used 100 million new positions at 1,000 nodes per move. Generations 1 to 5 each used 2.6 million at 1,000 nodes per move. Generation 0 learned from 2.2 million positions scored by the handwritten evaluation.
