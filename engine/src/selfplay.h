#ifndef SELFPLAY_H_INCLUDED
#define SELFPLAY_H_INCLUDED
#include <istream>
namespace Stockfish::TD {
// selfplay <file> <positions> <nodes> <seed> [net]
void selfplay(std::istream& is);
// match <netA> <netB> <pairs> <nodes> <seed> [nodesB]
void match(std::istream& is);
// randomgames <games> <seed>: prints games for the rules cross check
void random_games(std::istream& is);
}
#endif
