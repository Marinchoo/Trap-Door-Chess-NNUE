// Trap door chess rules written independently of the engine, on a plain mailbox board.
// Used only to cross check the engine. Squares are 0 to 63 with a1 = 0.
// The outer ring drops after ply 24, which is Black's 12th move.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
using namespace std;
typedef uint64_t U;
enum { E_, P, N, B, R, Q, K };
struct Rng {
    U s;
    U next() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s * 2685821657736338717ULL;
    }
};
static U Zp[2][7][64], Zs, Ze[65], Zc[16], Zply[26];
static bool ringSq[64];
struct M {
    uint8_t f, t, pr;
    bool operator==(const M &o) const {
        return f == o.f && t == o.t && pr == o.pr;
    }
};
struct Pos {
    int8_t b[64];
    int stm, ep, cr, ply, r50;
    bool small;
    int ks[2];
    U h;
};
// b: + white, - black. castling bits 1 K,2 Q,4 k,8 q
int DROP = 24; // ply of collapse (0=never)
static inline bool on(const Pos &p, int f, int r) {
    return p.small ? (f >= 1 && f <= 6 && r >= 1 && r <= 6) : (f >= 0 && f < 8 && r >= 0 && r < 8);
}
U hashOf(const Pos &p) {
    U h = 0;
    for (int i = 0; i < 64; i++)
        if (p.b[i])
            h ^= Zp[p.b[i] < 0][abs(p.b[i])][i];
    if (p.stm)
        h ^= Zs;
    h ^= Ze[p.ep < 0 ? 64 : p.ep] ^ Zc[p.cr];
    h ^= Zply[p.small ? 25 : min(p.ply, 24)];
    return h;
}
void init() {
    Rng r{88172645463325252ULL};
    for (auto &a : Zp)
        for (auto &b : a)
            for (auto &c : b)
                c = r.next();
    Zs = r.next();
    for (auto &x : Ze)
        x = r.next();
    for (auto &x : Zc)
        x = r.next();
    for (auto &x : Zply)
        x = r.next();
    for (int i = 0; i < 64; i++) {
        int f = i & 7, k = i >> 3;
        ringSq[i] = f == 0 || f == 7 || k == 0 || k == 7;
    }
}
Pos startpos() {
    Pos p;
    memset(&p, 0, sizeof p);
    int bk[] = {R, N, B, Q, K, B, N, R};
    for (int i = 0; i < 8; i++) {
        p.b[i] = bk[i];
        p.b[8 + i] = P;
        p.b[48 + i] = -P;
        p.b[56 + i] = -bk[i];
    }
    p.stm = 0;
    p.ep = -1;
    p.cr = 15;
    p.ks[0] = 4;
    p.ks[1] = 60;
    p.h = hashOf(p);
    return p;
}
static const int ND[8][2] = {{1, 2},   {2, 1},   {2, -1}, {1, -2},
                             {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2}},
                 KD[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
bool att(const Pos &p, int s, int by) {
    int f = s & 7, r = s >> 3, sg = by ? -1 : 1;
    int pr = r - (by ? -1 : 1);
    for (int d = -1; d <= 1; d += 2)
        if (on(p, f + d, pr) && p.b[pr * 8 + f + d] == sg * P)
            return 1;
    for (auto &d : ND)
        if (on(p, f + d[0], r + d[1]) && p.b[(r + d[1]) * 8 + f + d[0]] == sg * N)
            return 1;
    for (int i = 0; i < 8; i++) {
        int x = f + KD[i][0], y = r + KD[i][1];
        bool first = 1;
        while (on(p, x, y)) {
            int c = p.b[y * 8 + x] * sg;
            if (p.b[y * 8 + x]) {
                if (c == Q || (i < 4 ? c == R : c == B) || (first && c == K))
                    return 1;
                break;
            }
            first = 0;
            x += KD[i][0];
            y += KD[i][1];
        }
    }
    return 0;
}
bool inchk(const Pos &p, int c) {
    return att(p, p.ks[c], !c);
}
// returns false if illegal
bool make(const Pos &p, M m, Pos &q) {
    q = p;
    int pc = p.b[m.f], s = p.stm, a = abs(pc);
    q.r50++;
    q.ply++;
    if (p.b[m.t] || a == P)
        q.r50 = 0;
    q.b[m.f] = 0;
    q.b[m.t] = m.pr ? (s ? -m.pr : m.pr) : pc;
    q.ep = -1;
    if (a == P) {
        if (m.t == p.ep && p.ep >= 0)
            q.b[m.t + (s ? 8 : -8)] = 0;
        if (abs(m.t - m.f) == 16)
            q.ep = (m.t + m.f) / 2;
    }
    if (a == K) {
        q.ks[s] = m.t;
        if (abs((m.t & 7) - (m.f & 7)) == 2) {
            if (m.t > m.f) {
                q.b[m.t - 1] = q.b[m.f + 3];
                q.b[m.f + 3] = 0;
            } else {
                q.b[m.t + 1] = q.b[m.f - 4];
                q.b[m.f - 4] = 0;
            }
        }
        q.cr &= s ? 3 : 12;
    }
    for (int x : {(int)m.f, (int)m.t}) {
        if (x == 0)
            q.cr &= ~2;
        if (x == 7)
            q.cr &= ~1;
        if (x == 56)
            q.cr &= ~8;
        if (x == 63)
            q.cr &= ~4;
    }
    if (inchk(q, s))
        return 0;
    q.stm = !s;
    return 1;
}
// collapse: returns 0 none/ok, 1 white king lost, 2 black king lost, 3 both
int collapse(Pos &q) {
    int res = 0;
    for (int i = 0; i < 64; i++)
        if (ringSq[i]) {
            if (q.b[i] == K)
                res |= 1;
            if (q.b[i] == -K)
                res |= 2;
        }
    if (res)
        return res;
    for (int i = 0; i < 64; i++)
        if (ringSq[i])
            q.b[i] = 0;
    for (int f = 1; f < 7; f++) {
        if (q.b[48 + f] == P)
            q.b[48 + f] = Q;
        if (q.b[8 + f] == -P)
            q.b[8 + f] = -Q;
    }
    q.small = 1;
    q.cr = 0;
    q.r50 = 0;
    if (q.ep >= 0 && ringSq[q.ep])
        q.ep = -1;
    return res;
}
int gen(const Pos &p, M *o, bool caps = false) {
    int n = 0, sg = p.stm ? -1 : 1;
    int last = p.small ? (p.stm ? 1 : 6) : (p.stm ? 0 : 7), home = p.stm ? 6 : 1;
    for (int s = 0; s < 64; s++) {
        int c = p.b[s] * sg;
        if (c <= 0)
            continue;
        int f = s & 7, r = s >> 3;
        auto add = [&](int t) {
            if (c == P && (t >> 3) == last) {
                for (int k : {Q, N, R, B})
                    o[n++] = {(uint8_t)s, (uint8_t)t, (uint8_t)k};
            } else
                o[n++] = {(uint8_t)s, (uint8_t)t, 0};
        };
        if (c == P) {
            int y = r + sg;
            if (on(p, f, y)) {
                if (!p.b[y * 8 + f]) {
                    if (!caps || y == last)
                        add(y * 8 + f);
                    if (!caps && r == home && on(p, f, y + sg) && !p.b[(y + sg) * 8 + f])
                        add((y + sg) * 8 + f);
                }
                for (int d = -1; d <= 1; d += 2)
                    if (on(p, f + d, y)) {
                        int t = y * 8 + f + d;
                        if (p.b[t] * sg < 0 || t == p.ep)
                            add(t);
                    }
            }
        } else if (c == N || c == K) {
            for (int i = 0; i < 8; i++) {
                int x = f + (c == N ? ND[i][0] : KD[i][0]), y = r + (c == N ? ND[i][1] : KD[i][1]);
                if (!on(p, x, y))
                    continue;
                int t = y * 8 + x;
                if (p.b[t] * sg > 0 || (caps && !p.b[t]))
                    continue;
                add(t);
            }
            if (c == K && !caps && !p.small) {
                int bs = p.stm ? 56 : 0, k = p.stm ? p.cr >> 2 : p.cr & 3;
                if (s == bs + 4 && k && !att(p, s, !p.stm)) {
                    if ((k & 1) && !p.b[bs + 5] && !p.b[bs + 6] && !att(p, bs + 5, !p.stm))
                        add(bs + 6);
                    if ((k & 2) && !p.b[bs + 3] && !p.b[bs + 2] && !p.b[bs + 1] &&
                        !att(p, bs + 3, !p.stm))
                        add(bs + 2);
                }
            }
        } else
            for (int i = (c == B ? 4 : 0); i < (c == R ? 4 : 8); i++) {
                int x = f + KD[i][0], y = r + KD[i][1];
                while (on(p, x, y)) {
                    int t = y * 8 + x;
                    if (p.b[t]) {
                        if (p.b[t] * sg < 0)
                            add(t);
                        break;
                    }
                    if (!caps)
                        add(t);
                    x += KD[i][0];
                    y += KD[i][1];
                }
            }
    }
    return n;
}
U perft(const Pos &p, int d) {
    if (!d)
        return 1;
    M m[256];
    int n = gen(p, m);
    U c = 0;
    Pos q;
    for (int i = 0; i < n; i++)
        if (make(p, m[i], q))
            c += perft(q, d - 1);
    return c;
}

int legal(const Pos &p, M *o) {
    M m[256];
    int n = gen(p, m), c = 0;
    Pos q;
    for (int i = 0; i < n; i++)
        if (make(p, m[i], q))
            o[c++] = m[i];
    return c;
}
