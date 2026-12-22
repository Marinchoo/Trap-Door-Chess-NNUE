// Entry points of the browser build. See analyzer/build.sh.
#include <deque>
#include <emscripten.h>
#include <iostream>
#include <sstream>
#include <string>

#include "bitboard.h"
#include "movegen.h"
#include "position.h"
#include "uci.h"

using namespace Stockfish;

namespace {

UCIEngine* uci = nullptr;

const std::string Letters = " PNBRQK  pnbrqk";

std::string san(Position& pos, Move m) {
    const Square    from = m.from_sq(), to = m.to_sq();
    const PieceType pt = type_of(pos.moved_piece(m));
    std::string     s;

    if (m.type_of() == CASTLING)
        s = to > from ? "O-O" : "O-O-O";
    else
    {
        const bool capture = pos.capture(m);
        if (pt == PAWN)
        {
            if (capture)
                s += char('a' + file_of(from));
        }
        else
        {
            s += Letters[pt];
            bool other = false, sameFile = false, sameRank = false;
            for (Move x : MoveList<LEGAL>(pos))
                if (x.to_sq() == to && x.from_sq() != from && x.type_of() != CASTLING
                    && type_of(pos.moved_piece(x)) == pt)
                {
                    other = true;
                    sameFile |= file_of(x.from_sq()) == file_of(from);
                    sameRank |= rank_of(x.from_sq()) == rank_of(from);
                }
            if (other && (!sameFile || sameRank))
                s += char('a' + file_of(from));
            if (other && sameFile)
                s += char('1' + rank_of(from));
        }
        if (capture)
            s += 'x';
        s += UCIEngine::square(to);
        if (m.type_of() == PROMOTION)
            s += std::string("=") + Letters[m.promotion_type()];
    }

    StateInfo st;
    pos.do_move(m, st);
    if (!pos.drop_result() && pos.checkers())
        s += MoveList<LEGAL>(pos).size() ? '+' : '#';
    pos.undo_move(m);
    return s;
}

}  // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE void td_init() {
    static char  name[] = "/engine";
    static char* argv[] = {name, nullptr};
    Bitboards::init();
    Position::init();
    uci = new UCIEngine(1, argv);
}

EMSCRIPTEN_KEEPALIVE void td_command(const char* cmd) {
    uci->execute(cmd);
    std::cout << std::flush;
}

// Plays the moves from the FEN and describes every position on the way as JSON.
// It stops at the first move that is not legal.
EMSCRIPTEN_KEEPALIVE const char* td_game(const char* fen, const char* moves) {
    static std::string    out;
    Position              pos;
    std::deque<StateInfo> st(1);
    pos.set(fen, false, &st.back());

    std::istringstream is(moves);
    std::string        token, over, result = "*";
    auto               finish = [&]() {
        if (int r = pos.drop_result())
        {
            result = r == 1 ? "1-0" : r == 2 ? "0-1" : "1/2-1/2";
            over   = "drop";
        }
        else if (!MoveList<LEGAL>(pos).size())
        {
            over   = pos.checkers() ? "mate" : "stalemate";
            result = !pos.checkers() ? "1/2-1/2" : pos.side_to_move() == WHITE ? "0-1" : "1-0";
        }
        else if (pos.rule50_count() > 99 || pos.state()->repetition < 0)
            over = "draw", result = "1/2-1/2";
        return !over.empty();
    };

    out = "{\"start\":\"" + pos.fen() + "\",\"plies\":[";
    bool first = true;
    while (!finish() && is >> token)
    {
        const Move m = UCIEngine::to_move(pos, token);
        if (m == Move::none())
            break;
        const std::string name = san(pos, m);
        st.emplace_back();
        pos.do_move(m, st.back());
        out += std::string(first ? "" : ",") + "{\"uci\":\"" + UCIEngine::move(m, false)
             + "\",\"san\":\"" + name + "\",\"fen\":\"" + pos.fen()
             + "\",\"check\":" + (!pos.drop_result() && pos.checkers() ? "true" : "false")
             + ",\"drop\":" + (st.back().dropHere || pos.drop_result() ? "true" : "false") + "}";
        first = false;
    }
    out += "],\"legal\":[";
    if (over.empty())
    {
        first = true;
        for (Move m : MoveList<LEGAL>(pos))
        {
            out += std::string(first ? "" : ",") + "[\"" + UCIEngine::move(m, false) + "\",\""
                 + san(pos, m) + "\"]";
            first = false;
        }
    }
    out += "],\"over\":\"" + over + "\",\"result\":\"" + result + "\"}";
    return out.c_str();
}
}
