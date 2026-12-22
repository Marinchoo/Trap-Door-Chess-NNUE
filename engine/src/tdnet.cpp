#include "tdnet.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#if defined(__AVX2__)
    #include <immintrin.h>
#elif defined(__ARM_NEON)
    #include <arm_neon.h>
#elif defined(__wasm_simd128__)
    #include <wasm_simd128.h>
#endif

#include "bitboard.h"
#include "position.h"

namespace Stockfish::TD {

bool Networks::load(const std::string& path) {
    loaded = false;
    std::ifstream f(path, std::ios::binary);
    std::int32_t  h[4];
    if (!f.read(reinterpret_cast<char*>(h), sizeof(h)) || h[0] != MAGIC || h[1] != L1
        || h[2] != INPUTS || h[3] != BUCKETS)
        return false;
    for (auto& p : phase)
    {
        f.read(reinterpret_cast<char*>(p.ft), sizeof(p.ft));
        f.read(reinterpret_cast<char*>(p.ftBias), sizeof(p.ftBias));
        f.read(reinterpret_cast<char*>(p.out), sizeof(p.out));
        f.read(reinterpret_cast<char*>(p.outBias), sizeof(p.outBias));
    }
    return loaded = bool(f);
}

// 8x8 phase: by plies left, one bucket each for the last 8 plies.
// 6x6 phase: by number of pieces.
int bucket(const Position& pos) {
    if (!pos.dropped())
    {
        int left = std::clamp(DropPly - pos.game_ply(), 1, DropPly);
        return left <= 8 ? left - 1 : 8 + (left - 9) / 4;
    }
    return std::min((pos.count<ALL_PIECES>() - 2) / 2, BUCKETS - 1);
}

int Networks::evaluate(const Position& pos) const {

    const Phase& n   = phase[pos.dropped()];
    const Color  stm = pos.side_to_move();
    const int    b   = bucket(pos);
    std::int64_t sum = 0;

    for (int side = 0; side < 2; ++side)
    {
        const Color persp = side ? ~stm : stm;
        int         flip  = persp == BLACK ? 56 : 0;
        if (file_of(pos.square<KING>(persp)) >= FILE_E)
            flip ^= 7;

        const std::int16_t* rows[33];
        int                 cnt = 0;
        for (Bitboard bb = pos.pieces(); bb && cnt < 32;)
        {
            const Square s  = pop_lsb(bb);
            const Piece  pc = pos.piece_on(s);
            rows[cnt++] =
              n.ft[((color_of(pc) == persp ? 0 : 6) + type_of(pc) - 1) * 64 + (int(s) ^ flip)];
        }
        const std::int16_t* w = n.out[b] + side * L1;
#if defined(__AVX512BW__)
        __m512i       acc  = _mm512_setzero_si512();
        const __m512i zero = _mm512_setzero_si512(), one = _mm512_set1_epi16(QA);
        for (int i = 0; i < L1; i += 32)
        {
            __m512i v = _mm512_load_si512(n.ftBias + i);
            for (int k = 0; k < cnt; ++k)
                v = _mm512_add_epi16(v, _mm512_load_si512(rows[k] + i));
            v   = _mm512_min_epi16(_mm512_max_epi16(v, zero), one);
            acc = _mm512_add_epi32(
              acc, _mm512_madd_epi16(v, _mm512_mullo_epi16(v, _mm512_loadu_si512(w + i))));
        }
        sum += _mm512_reduce_add_epi32(acc);
#elif defined(__AVX2__)
        __m256i       acc  = _mm256_setzero_si256();
        const __m256i zero = _mm256_setzero_si256(), one = _mm256_set1_epi16(QA);
        for (int i = 0; i < L1; i += 16)
        {
            __m256i v = _mm256_loadu_si256((const __m256i*) (n.ftBias + i));
            for (int k = 0; k < cnt; ++k)
                v = _mm256_add_epi16(v, _mm256_loadu_si256((const __m256i*) (rows[k] + i)));
            v   = _mm256_min_epi16(_mm256_max_epi16(v, zero), one);
            acc = _mm256_add_epi32(
              acc,
              _mm256_madd_epi16(
                v, _mm256_mullo_epi16(v, _mm256_loadu_si256((const __m256i*) (w + i)))));
        }
        alignas(32) std::int32_t t[8];
        _mm256_store_si256((__m256i*) t, acc);
        for (int x : t)
            sum += x;
#elif defined(__ARM_NEON)
        int32x4_t       acc  = vdupq_n_s32(0);
        const int16x8_t zero = vdupq_n_s16(0), one = vdupq_n_s16(QA);
        for (int i = 0; i < L1; i += 32)
        {
            int16x8x4_t v = vld1q_s16_x4(n.ftBias + i);
            for (int k = 0; k < cnt; ++k)
            {
                const int16x8x4_t r = vld1q_s16_x4(rows[k] + i);
                for (int q = 0; q < 4; ++q)
                    v.val[q] = vaddq_s16(v.val[q], r.val[q]);
            }
            for (int q = 0; q < 4; ++q)
            {
                const int16x8_t c = vminq_s16(vmaxq_s16(v.val[q], zero), one);
                const int16x8_t m = vmulq_s16(c, vld1q_s16(w + i + 8 * q));
                acc               = vmlal_s16(acc, vget_low_s16(c), vget_low_s16(m));
                acc               = vmlal_s16(acc, vget_high_s16(c), vget_high_s16(m));
            }
        }
        sum += std::int64_t(vgetq_lane_s32(acc, 0)) + vgetq_lane_s32(acc, 1)
             + vgetq_lane_s32(acc, 2) + vgetq_lane_s32(acc, 3);
#elif defined(__wasm_simd128__)
        v128_t       acc  = wasm_i32x4_splat(0);
        const v128_t zero = wasm_i16x8_splat(0), one = wasm_i16x8_splat(QA);
        for (int i = 0; i < L1; i += 32)
        {
            v128_t v[4];
            for (int q = 0; q < 4; ++q)
                v[q] = wasm_v128_load(n.ftBias + i + 8 * q);
            for (int k = 0; k < cnt; ++k)
                for (int q = 0; q < 4; ++q)
                    v[q] = wasm_i16x8_add(v[q], wasm_v128_load(rows[k] + i + 8 * q));
            for (int q = 0; q < 4; ++q)
            {
                const v128_t c = wasm_i16x8_min(wasm_i16x8_max(v[q], zero), one);
                const v128_t m = wasm_i16x8_mul(c, wasm_v128_load(w + i + 8 * q));
                acc            = wasm_i32x4_add(acc, wasm_i32x4_dot_i16x8(c, m));
            }
        }
        sum += std::int64_t(wasm_i32x4_extract_lane(acc, 0)) + wasm_i32x4_extract_lane(acc, 1)
             + wasm_i32x4_extract_lane(acc, 2) + wasm_i32x4_extract_lane(acc, 3);
#else
        for (int i = 0; i < L1; ++i)
        {
            int v = n.ftBias[i];
            for (int k = 0; k < cnt; ++k)
                v += rows[k][i];
            v = std::clamp(v, 0, QA);
            sum += v * v * w[i];
        }
#endif
    }
    return int((sum / QA + n.outBias[b]) * SCALE / (QA * QB));
}

// Used before any network exists, to start the training loop.
int handwritten(const Position& pos) {
    static constexpr int V8[7] = {0, 208, 666, 686, 1040, 1976, 0};
    static constexpr int V6[7] = {0, 208, 686, 666, 978, 1872, 0};
    const bool           small = pos.dropped();
    const double         u     = small ? 0 : double(std::min(pos.game_ply(), DropPly)) / DropPly;
    int                  score = 0;
    for (Bitboard bb = pos.pieces(); bb;)
    {
        const Square    s  = pop_lsb(bb);
        const Piece     pc = pos.piece_on(s);
        const PieceType pt = type_of(pc);
        const int       r  = relative_rank(color_of(pc), s);
        const double    cd =
          std::max(std::abs(file_of(s) - 3.5), std::abs(rank_of(s) - 3.5));
        int v = (small ? V6 : V8)[pt];
        if (!small && (RingBB & s))
            v -= pt == KING ? int(125 + 1040 * u * u)
                            : int(v * (pt == PAWN ? 0.8 : 0.75) * (0.25 + 0.75 * u * u));
        v += pt == PAWN ? r * 12 + (cd < 2 ? 16 : 0)
           : pt == KING ? (small ? int(cd * 16) : 0)
                        : int((3.5 - cd) * (pt == KNIGHT ? 29 : 12));
        score += color_of(pc) == WHITE ? v : -v;
    }
    return (pos.side_to_move() == WHITE ? score : -score) + 20;
}
}
