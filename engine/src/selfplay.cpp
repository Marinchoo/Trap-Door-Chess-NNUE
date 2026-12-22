#include "selfplay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "engine.h"
#include "misc.h"
#include "movegen.h"
#include "position.h"
#include "uci.h"

namespace Stockfish::TD {
namespace {

constexpr auto Start = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

struct Record {  // 32 bytes, read by the trainer
    std::uint64_t occ;
    std::uint8_t  pcs[16];
    std::int16_t  score;   // side to move view
    std::uint8_t  result;  // side to move view: 0 loss, 1 draw, 2 win, 3 unknown
    std::uint8_t  stm;
    std::uint8_t  ply;
    std::uint8_t  dropped;
    std::uint16_t pad;
};
static_assert(sizeof(Record) == 32);

Record encode(const Position& p, Value score) {
    Record r{};
    r.occ = p.pieces();
    int i = 0;
    for (Bitboard b = p.pieces(); b; ++i)
        r.pcs[i / 2] |= std::uint8_t(p.piece_on(pop_lsb(b)) << (4 * (i & 1)));
    r.score   = std::int16_t(std::clamp(int(score), -8000, 8000));
    r.stm     = p.side_to_move();
    r.ply     = std::uint8_t(std::min(p.game_ply(), 255));
    r.dropped = p.dropped();
    return r;
}

struct Game {
    Position              pos;
    std::deque<StateInfo> st;
    std::vector<Move>     moves;
    Game() {
        st.emplace_back();
        pos.set(Start, false, &st.back());
    }
    void play(Move m) {
        st.emplace_back();
        pos.do_move(m, st.back());
        moves.push_back(m);
    }
    // -1 running, else 0 Black wins, 1 draw, 2 White wins
    int over(int* why = nullptr) const {
        auto end = [&](int r, int w) { if (why) *why = w; return r; };
        if (int r = pos.drop_result())
            return end(r == 3 ? 1 : r == 1 ? 2 : 0, 1);
        if (!MoveList<LEGAL>(pos).size())
            return end(!pos.checkers() ? 1 : pos.side_to_move() == WHITE ? 0 : 2, 2);
        if (pos.rule50_count() > 99 || pos.state()->repetition < 0)
            return end(1, 3);
        if (pos.dropped() && pos.count<ALL_PIECES>() <= 3 && !pos.pieces(PAWN, ROOK, QUEEN))
            return end(1, 4);
        return -1;
    }
};

std::unique_ptr<Engine> make_engine(const std::string& net) {
    auto e = std::make_unique<Engine>();
    e->set_on_verify_networks({});
    e->set_on_iter([](const auto&) {});
    e->set_on_update_no_moves([](const auto&) {});
    e->set_on_update_full([](const auto&) {});
    e->set_on_bestmove([](const auto&, const auto&) {});
    e->set_tt_size(2);
    e->load_network(net);
    return e;
}

std::pair<Move, Value> think(Engine& e, const Game& g, std::uint64_t nodes) {
    Search::LimitsType l;
    l.startTime = now();
    l.nodes     = nodes;
    e.set_history(Start, g.moves);
    e.go(l);
    e.wait_for_search_finished();
    return e.best_line();
}

Move random_move(const Position& p, PRNG& rng) {
    const MoveList<LEGAL> ml(p);
    return *(ml.begin() + rng.rand<std::uint64_t>() % ml.size());
}

}  // namespace

void selfplay(std::istream& is) {
    std::string   file, net = "none";
    std::uint64_t target = 0, nodes = 1000, seed = 1;
    is >> file >> target >> nodes >> seed >> net;
    PRNG  rng(seed * 0x9E3779B97F4A7C15ULL + 77);
    FILE* f = std::fopen(file.c_str(), "ab");
    if (!f)
        return;
    auto          e       = make_engine(net);
    std::uint64_t written = 0, games = 0;
    std::uint64_t res[3] = {}, ringLoss = 0;

    while (written < target)
    {
        Game                g;
        std::vector<Record> recs;
        size_t              clean  = 0;  // records before this index precede a random move
        const int           rnd    = 1 + int(rng.rand<std::uint64_t>() % 8);
        int                 result = -1, big = 0, flat = 0, why = 0;
        e->search_clear();
        for (;;)
        {
            if ((result = g.over(&why)) >= 0)
                break;
            const int ply = g.pos.game_ply();
            if (ply < rnd || (ply < 40 && rng.rand<std::uint64_t>() % 24 == 0))
            {
                g.play(random_move(g.pos, rng));
                clean = recs.size();
                continue;
            }
            auto [m, v] = think(*e, g, nodes);
            if (ply == rnd && std::abs(v) > 900)
                break;  // lopsided opening
            if (!g.pos.checkers() && !g.pos.capture_stage(m) && std::abs(v) < 5000)
                recs.push_back(encode(g.pos, v));
            big  = std::abs(v) > 3000 ? big + 1 : 0;
            flat = std::abs(v) < 8 ? flat + 1 : 0;
            if (std::abs(v) > 20000 || (big >= 6 && g.pos.dropped()))
            {
                result = (v > 0) == (g.pos.side_to_move() == WHITE) ? 2 : 0;
                break;
            }
            if ((flat >= 12 && ply > 90) || ply > 260)
            {
                result = 1;
                break;
            }
            g.play(m);
        }
        if (result < 0)
            continue;
        for (size_t i = 0; i < recs.size(); ++i)
            recs[i].result = i < clean ? 3 : recs[i].stm == WHITE ? result : 2 - result;
        std::fwrite(recs.data(), sizeof(Record), recs.size(), f);
        written += recs.size();
        ++games;
        ++res[result];
        ringLoss += why == 1;
    }
    std::fclose(f);
    std::cout << "selfplay positions " << written << " games " << games << " white " << res[2]
              << " draw " << res[1] << " black " << res[0] << " endedAtDrop " << ringLoss
              << std::endl;
}

void match(std::istream& is) {
    std::string   a, b;
    std::uint64_t pairs = 10, nodes = 5000, seed = 1, nodesB = 0;
    is >> a >> b >> pairs >> nodes >> seed >> nodesB;
    if (!nodesB)
        nodesB = nodes;
    PRNG rng(seed * 0x9E3779B97F4A7C15ULL + 99);
    auto ea = make_engine(a), eb = make_engine(b);
    int  w = 0, d = 0, l = 0, white = 0, ring = 0, penta[5] = {};
    long plies = 0;
    for (std::uint64_t p = 0; p < pairs; ++p)
    {
        std::vector<Move> open;
        // A random opening that the engine under test considers playable
        for (;;)
        {
            Game      g;
            const int n  = 2 + int(rng.rand<std::uint64_t>() % 5);
            bool      ok = true;
            for (int i = 0; i < n && ok; ++i)
                if (ok = g.over() < 0; ok)
                    g.play(random_move(g.pos, rng));
            if (ok && g.over() < 0 && std::abs(think(*eb, g, 5000).second) < 300)
            {
                open = g.moves;
                break;
            }
        }
        int pairScore = 0;
        for (int side = 0; side < 2; ++side)
        {
            ea->search_clear();
            eb->search_clear();
            Game g;
            for (Move m : open)
                g.play(m);
            int result, big = 0, why = 0;
            for (;;)
            {
                if ((result = g.over(&why)) >= 0)
                    break;
                if (g.pos.game_ply() > 300)
                {
                    result = 1;
                    break;
                }
                const bool aMoves = (g.pos.side_to_move() == WHITE) == (side == 0);
                auto [m, v]       = think(aMoves ? *ea : *eb, g, aMoves ? nodes : nodesB);
                big               = std::abs(v) > 3000 ? big + 1 : 0;
                if (big >= 6 && g.pos.dropped())
                {
                    result = (v > 0) == (g.pos.side_to_move() == WHITE) ? 2 : 0;
                    break;
                }
                g.play(m);
            }
            const int s = side == 0 ? result : 2 - result;
            (s == 2 ? w : s == 1 ? d : l)++;
            white += result;
            ring += why == 1;
            plies += g.pos.game_ply();
            pairScore += s;
        }
        penta[pairScore]++;
    }
    std::cout << "match W " << w << " D " << d << " L " << l << " penta " << penta[0] << " "
              << penta[1] << " " << penta[2] << " " << penta[3] << " " << penta[4] << " whitePoints "
              << white / 2.0 << " endedAtDrop " << ring << " plies " << plies << std::endl;
}

void random_games(std::istream& is) {
    std::uint64_t games = 10, seed = 1;
    is >> games >> seed;
    PRNG rng(seed * 0x9E3779B97F4A7C15ULL + 5);
    static const std::string Pc = " PNBRQK  pnbrqk";
    std::string              out;
    for (std::uint64_t n = 0; n < games; ++n)
    {
        Game g;
        out += "G\n";
        for (int i = 0; i < 160; ++i)
        {
            const Position& p = g.pos;
            if (p.drop_result())
            {
                out += "R " + std::to_string(p.drop_result()) + "\n";
                break;
            }
            std::vector<std::string> ms;
            for (Move m : MoveList<LEGAL>(p))
            {
                ms.push_back(UCIEngine::move(m, false));
                // exercise the check, pseudo legality and undo paths as well
                StateInfo   s;
                std::string before = p.fen();
                bool        ok     = p.pseudo_legal(m) && p.legal(m);
                bool        gc     = p.gives_check(m);
                Position&   q      = g.pos;
                q.do_move(m, s);
                if (!q.drop_result() && !s.dropHere)
                    ok = ok && gc == bool(q.checkers());
                q.undo_move(m);
                if (!ok || before != p.fen())
                    out += "BAD " + before + " " + ms.back() + "\n";
            }
            std::sort(ms.begin(), ms.end());
            out += "P ";
            for (Square s = SQ_A1; s <= SQ_H8; ++s)
                out += p.empty(s) ? '.' : Pc[p.piece_on(s)];
            out += p.checkers() ? " +" : " -";
            for (auto& m : ms)
                out += " " + m;
            out += "\n";
            if (ms.empty())
                break;
            // Favour king and pawn moves so many games survive the drop
            Move m = random_move(p, rng);
            for (int k = 0; k < 2 && type_of(p.moved_piece(m)) != PAWN; ++k)
                m = random_move(p, rng);
            if (RingBB & p.square<KING>(p.side_to_move()) && p.game_ply() > 14)
                for (Move x : MoveList<LEGAL>(p))
                    if (type_of(p.moved_piece(x)) == KING && (InnerBB & x.to_sq()))
                        m = x;
            out += "M " + UCIEngine::move(m, false) + "\n";
            g.play(m);
        }
        std::fwrite(out.data(), 1, out.size(), stdout);
        out.clear();
    }
    std::fflush(stdout);
}
}
