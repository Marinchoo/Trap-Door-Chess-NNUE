#include "evaluate.h"

#include <algorithm>
#include <sstream>

#include "position.h"

namespace Stockfish {

// Static evaluation from the point of view of the side to move.
Value Eval::evaluate(const TD::Networks& networks, const Position& pos, int optimism) {
    int nn       = networks.loaded ? networks.evaluate(pos) : TD::handwritten(pos);
    int material = 535 * pos.count<PAWN>() + pos.non_pawn_material();
    int v        = nn + optimism * (7777 + material) / 77777;
    v -= v * pos.rule50_count() / 212;
    return std::clamp(v, VALUE_TB_LOSS_IN_MAX_PLY + 1, VALUE_TB_WIN_IN_MAX_PLY - 1);
}

std::string Eval::trace(Position& pos, const TD::Networks& networks) {
    std::stringstream ss;
    if (pos.checkers())
        return "Final evaluation: none (in check)";
    int v = evaluate(networks, pos, 0);
    ss << "Phase: " << (pos.dropped() ? "6x6" : "8x8") << "\nFinal evaluation "
       << 0.01 * (pos.side_to_move() == WHITE ? v : -v) * 100 / PawnValue << " (white side)\n";
    return ss.str();
}
}
