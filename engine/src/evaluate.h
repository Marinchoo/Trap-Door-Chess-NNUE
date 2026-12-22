#ifndef EVALUATE_H_INCLUDED
#define EVALUATE_H_INCLUDED

#include <string>

#include "tdnet.h"
#include "types.h"

namespace Stockfish {
class Position;
namespace Eval {
std::string trace(Position& pos, const TD::Networks& networks);
Value       evaluate(const TD::Networks& networks, const Position& pos, int optimism);
}
}
#endif
