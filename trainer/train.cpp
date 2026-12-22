// CPU trainer for the trap door networks. (768 -> 256)x2 -> 1 with output buckets, SCReLU, Adam.
// Usage: train <out.net> <epochs> <lr> <lambda> <init checkpoint or -> <data files...>
#include <bits/stdc++.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
using namespace std;
constexpr int L1 = 256, IN = 768, BK = 12, QA = 255, QB = 64;
constexpr float K = 400;
struct Rec {
    uint64_t occ;
    uint8_t pcs[16];
    int16_t score;
    uint8_t result, stm, ply, dropped;
    uint16_t pad;
};
struct alignas(64) Par {
    float ft[IN + 1][L1];
    float out[BK][2 * L1];
    float ob[BK];
}; // ft[IN] is the bias
struct Pos {
    int n;
    uint16_t f[2][33];
    int b;
    float target, wdl, sc;
    bool d;
};
static void decode(const Rec &r, Pos &p, float lam) {
    int pc[32], sq[32], n = 0;
    for (uint64_t b = r.occ; b; b &= b - 1, n++) {
        sq[n] = __builtin_ctzll(b);
        pc[n] = (r.pcs[n / 2] >> (4 * (n & 1))) & 15;
    }
    int k[2] = {0, 0};
    for (int i = 0; i < n; i++) {
        if (pc[i] == 6)
            k[0] = sq[i];
        if (pc[i] == 14)
            k[1] = sq[i];
    }
    p.n = n;
    p.d = r.dropped;
    for (int s = 0; s < 2; s++) {
        int persp = s ? !r.stm : r.stm, flip = persp ? 56 : 0;
        if ((k[persp] & 7) >= 4)
            flip ^= 7;
        for (int i = 0; i < n; i++)
            p.f[s][i] =
                ((pc[i] >> 3) == persp ? 0 : 6) * 64 + ((pc[i] & 7) - 1) * 64 + (sq[i] ^ flip);
    }
    if (!r.dropped) {
        int left = max(1, min(24, 24 - r.ply));
        p.b = left <= 8 ? left - 1 : 8 + (left - 9) / 4;
    } else
        p.b = min((n - 2) / 2, BK - 1);
    float sc = 1 / (1 + exp(-r.score / K));
    p.sc = sc;
    p.wdl = r.result == 3 ? sc : r.result / 2.f;
    p.target = r.result == 3 ? sc : lam * sc + (1 - lam) * p.wdl;
}
struct Net {
    Par w, m, v;
};
static float forward(const Par &w, const Pos &p, float acc[2][L1]) {
    float y = w.ob[p.b];
    for (int s = 0; s < 2; s++) {
        float *a = acc[s];
        memcpy(a, w.ft[IN], sizeof(float) * L1);
        for (int i = 0; i < p.n; i++) {
            const float *r = w.ft[p.f[s][i]];
            for (int j = 0; j < L1; j++)
                a[j] += r[j];
        }
        const float *o = w.out[p.b] + s * L1;
        float t = 0;
#pragma omp simd reduction(+ : t)
        for (int j = 0; j < L1; j++) {
            float c = min(1.f, max(0.f, a[j]));
            t += c * c * o[j];
        }
        y += t;
    }
    return y;
}
int main(int c, char **v) {
    string out = v[1];
    int ep = atoi(v[2]);
    float lr0 = atof(v[3]), lam = atof(v[4]);
    string ini = v[5];
    vector<Rec> D;
    for (int i = 6; i < c; i++) {
        FILE *f = fopen(v[i], "rb");
        struct stat st;
        fstat(fileno(f), &st);
        size_t o = D.size(), n = st.st_size / 32;
        D.resize(o + n);
        if (fread(&D[o], 32, n, f) != n)
            return 1;
        fclose(f);
    }
    mt19937_64 g(1);
    // Hold out whole blocks so that neighbours from one game do not leak into validation
    vector<uint32_t> tr[2], va[2];
    for (size_t i = 0; i < D.size(); i++) {
        bool h = ((i / 2000) * 2654435761u >> 7) % 50 == 0;
        (h ? va : tr)[D[i].dropped].push_back(i);
    }
    printf("positions %zu train 8x8 %zu 6x6 %zu\n", D.size(), tr[0].size(), tr[1].size());
    static Net N[2];
    const int T = 4;
    static Par G[4];
    const int BS = 8192;
    for (int ph = 0; ph < 2; ph++) {
        auto &w = N[ph].w;
        uniform_real_distribution<float> u(-0.1f, 0.1f);
        for (auto &r : w.ft)
            for (float &x : r)
                x = u(g) * 0.5f;
        for (float &x : w.ft[IN])
            x = 0.3f;
        for (auto &r : w.out)
            for (float &x : r)
                x = u(g) * 0.3f;
    }
    if (ini != "-") {
        FILE *f = fopen((ini + ".ckpt").c_str(), "rb");
        if (f) {
            for (int ph = 0; ph < 2; ph++)
                if (fread(&N[ph].w, sizeof(Par), 1, f) != 1)
                    return 1;
            fclose(f);
            puts("resumed");
        }
    }
    for (int ph = 0; ph < 2; ph++) {
        auto &idx = tr[ph];
        Net &n = N[ph];
        size_t steps = idx.size() / BS * ep, st = 0;
        double t0 = time(0);
        for (int e = 0; e < ep; e++) {
            shuffle(idx.begin(), idx.end(), g);
            double loss = 0;
            size_t bn = idx.size() / BS;
            for (size_t b = 0; b < bn; b++, st++) {
                vector<thread> th;
                double ls[4] = {};
                for (int t = 0; t < T; t++)
                    th.emplace_back([&, t] {
                        Par &gr = G[t];
                        memset(&gr, 0, sizeof gr);
                        alignas(64) float acc[2][L1], ga[L1];
                        Pos p;
                        for (int i = BS / T * t; i < BS / T * (t + 1); i++) {
                            decode(D[idx[b * BS + i]], p, lam);
                            float y = forward(n.w, p, acc);
                            float s = 1 / (1 + exp(-y)), d = s - p.target;
                            ls[t] += d * d;
                            float gy = 2 * d * s * (1 - s) / BS;
                            gr.ob[p.b] += gy;
                            for (int sd = 0; sd < 2; sd++) {
                                float *o = n.w.out[p.b] + sd * L1, *go = gr.out[p.b] + sd * L1,
                                      *a = acc[sd];
                                for (int j = 0; j < L1; j++) {
                                    float c = min(1.f, max(0.f, a[j]));
                                    go[j] += gy * c * c;
                                    ga[j] = (a[j] > 0 && a[j] < 1) ? gy * 2 * c * o[j] : 0;
                                }
                                for (int i2 = 0; i2 < p.n; i2++) {
                                    float *r = gr.ft[p.f[sd][i2]];
                                    for (int j = 0; j < L1; j++)
                                        r[j] += ga[j];
                                }
                                for (int j = 0; j < L1; j++)
                                    gr.ft[IN][j] += ga[j];
                            }
                        }
                    });
                for (auto &x : th)
                    x.join();
                for (double x : ls)
                    loss += x;
                float prog = float(st) / steps,
                      lr = lr0 * (st < 200 ? st / 200.f : 1) *
                           (0.02f + 0.98f * 0.5f * (1 + cos(M_PI * prog)));
                float b1 = 0.9f, b2 = 0.999f, c1 = 1 / (1 - pow(b1, st + 1.f)),
                      c2 = 1 / (1 - pow(b2, st + 1.f));
                float *W = (float *)&n.w, *M = (float *)&n.m, *V = (float *)&n.v;
                size_t P = sizeof(Par) / 4;
                th.clear();
                for (int t = 0; t < T; t++)
                    th.emplace_back([&, t] {
                        float *g0 = (float *)&G[0], *g1 = (float *)&G[1], *g2 = (float *)&G[2],
                              *g3 = (float *)&G[3];
                        float lim = 127.f / 64;
                        size_t ftn = (IN + 1) * L1;
                        for (size_t i = P * t / T; i < P * (t + 1) / T; i++) {
                            float q = g0[i] + g1[i] + g2[i] + g3[i];
                            M[i] = b1 * M[i] + (1 - b1) * q;
                            V[i] = b2 * V[i] + (1 - b2) * q * q;
                            W[i] -= lr * (M[i] * c1 / (sqrtf(V[i] * c2) + 1e-8f));
                            W[i] = max(-lim, min(lim, W[i]));
                            (void)ftn;
                        }
                    });
                for (auto &x : th)
                    x.join();
            }
            // validation
            double vs = 0, vr = 0;
            long cr = 0;
            {
                vector<thread> th;
                double a1[4] = {}, a2[4] = {};
                long a3[4] = {};
                for (int t = 0; t < T; t++)
                    th.emplace_back([&, t] {
                        alignas(64) float acc[2][L1];
                        Pos p;
                        for (size_t i = t; i < va[ph].size(); i += T) {
                            const Rec &r = D[va[ph][i]];
                            decode(r, p, lam);
                            float s = 1 / (1 + exp(-forward(n.w, p, acc)));
                            a1[t] += (s - p.sc) * (s - p.sc);
                            if (r.result != 3) {
                                a2[t] += (s - p.wdl) * (s - p.wdl);
                                a3[t]++;
                            }
                        }
                    });
                for (auto &x : th)
                    x.join();
                for (int t = 0; t < T; t++)
                    vs += a1[t], vr += a2[t], cr += a3[t];
            }
            printf("%s epoch %d train %.5f val score %.5f result %.5f  %.0fs\n", ph ? "6x6" : "8x8",
                   e + 1, loss / (bn * BS), vs / va[ph].size(), vr / cr, time(0) - t0);
            fflush(stdout);
        }
    }
    FILE *f = fopen(out.c_str(), "wb");
    int h[4] = {0x54444E32, L1, IN, BK};
    fwrite(h, 4, 4, f);
    auto w16 = [&](float x, int q) {
        int16_t z = lrintf(x * q);
        fwrite(&z, 2, 1, f);
    };
    for (int ph = 0; ph < 2; ph++) {
        Par &w = N[ph].w;
        for (int i = 0; i <= IN; i++)
            for (float x : w.ft[i])
                w16(x, QA);
        for (auto &r : w.out)
            for (float x : r)
                w16(x, QB);
        for (float x : w.ob) {
            int32_t z = lrintf(x * QA * QB);
            fwrite(&z, 4, 1, f);
        }
    }
    fclose(f);
    f = fopen((out + ".ckpt").c_str(), "wb");
    for (int ph = 0; ph < 2; ph++)
        fwrite(&N[ph].w, sizeof(Par), 1, f);
    fclose(f);
}
