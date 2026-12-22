// Trap door chess evaluation: two small NNUE networks (8x8 phase with a drop
// clock, 6x6 phase after the drop), plus a handwritten fallback.
// Part of a Stockfish derivative, GPLv3 or later.
#ifndef TDNET_H_INCLUDED
#define TDNET_H_INCLUDED

#include <cstdint>
#include <string>

namespace Stockfish {
class Position;

namespace TD {
constexpr int L1       = 256;
constexpr int INPUTS   = 768;
constexpr int BUCKETS  = 12;
constexpr int QA       = 255;
constexpr int QB       = 64;
constexpr int SCALE    = 400;
constexpr int MAGIC    = 0x54444E32;  // "TDN2"

struct alignas(64) Phase {
    std::int16_t ft[INPUTS][L1];
    std::int16_t ftBias[L1];
    std::int16_t out[BUCKETS][2 * L1];
    std::int32_t outBias[BUCKETS];
};

struct Networks {
    Phase phase[2];
    bool  loaded = false;
    bool  load(const std::string& path);
    int   evaluate(const Position& pos) const;  // side to move view, internal units
};

int handwritten(const Position& pos);
int bucket(const Position& pos);
}
}
#endif
