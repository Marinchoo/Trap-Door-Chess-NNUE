// CPU trainer for the trap door networks: (768 -> 256)x2 -> 1 with output buckets.
//
// Usage: train <out.net> <passes> <validation file> <data files...>
//   Options through the environment: LR (0.001), LAMBDA (0.7), THREADS, BUFFER_FILES (12)
//
// The validation file is never trained on. The data files are read a few
// at a time, so memory use does not grow with the amount of data. Progress is
// saved to <out.net>.state after every buffer, and a restart continues from it.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>

constexpr int   L1 = 256, INPUTS = 768, BUCKETS = 12, QA = 255, QB = 64, DROP_PLY = 24;
constexpr float SCORE_SCALE = 400;
constexpr int   BATCH = 8192;

struct Record {
    std::uint64_t occ;
    std::uint8_t  pcs[16];
    std::int16_t  score;                        // side to move view
    std::uint8_t  result, stm, ply, dropped;    // result: 0 loss, 1 draw, 2 win, 3 unknown
    std::uint16_t pad;
};
static_assert(sizeof(Record) == 32);

struct Params {
    float ft[INPUTS + 1][L1];  // the last row is the bias
    float out[BUCKETS][2 * L1];
    float outBias[BUCKETS];
};
constexpr std::size_t PARAMS = sizeof(Params) / sizeof(float);

struct Net {
    Params        w, m, v;
    std::uint64_t step;
};

struct Sample {
    int           n, bucket;
    std::uint16_t f[2][32];
    float         score, result, target;
};

static float sigmoid(float x) { return 1 / (1 + std::exp(-x)); }

// Must match Networks::evaluate and bucket() in engine/src/tdnet.cpp
static void decode(const Record& r, Sample& s, float lambda) {
    int pc[32], sq[32], king[2] = {0, 0}, n = 0;
    for (std::uint64_t b = r.occ; b && n < 32; b &= b - 1, ++n)
    {
        sq[n] = __builtin_ctzll(b);
        pc[n] = (r.pcs[n / 2] >> (4 * (n & 1))) & 15;
        if ((pc[n] & 7) == 6)
            king[pc[n] >> 3] = sq[n];
    }
    s.n = n;
    for (int side = 0; side < 2; ++side)
    {
        const int persp = side ? !r.stm : r.stm;
        const int flip  = (persp ? 56 : 0) ^ ((king[persp] & 7) >= 4 ? 7 : 0);
        for (int i = 0; i < n; ++i)
            s.f[side][i] = std::uint16_t(
              (((pc[i] >> 3) == persp ? 0 : 6) + (pc[i] & 7) - 1) * 64 + (sq[i] ^ flip));
    }
    if (r.dropped)
        s.bucket = std::min((n - 2) / 2, BUCKETS - 1);
    else
    {
        const int left = std::clamp(DROP_PLY - int(r.ply), 1, DROP_PLY);
        s.bucket       = left <= 8 ? left - 1 : 8 + (left - 9) / 4;
    }
    s.score  = sigmoid(r.score / SCORE_SCALE);
    s.result = r.result == 3 ? s.score : r.result / 2.f;
    s.target = lambda * s.score + (1 - lambda) * s.result;
}

static float forward(const Params& w, const Sample& s, float acc[2][L1]) {
    float y = w.outBias[s.bucket];
    for (int side = 0; side < 2; ++side)
    {
        float* a = acc[side];
        std::memcpy(a, w.ft[INPUTS], sizeof(float) * L1);
        for (int i = 0; i < s.n; ++i)
        {
            const float* row = w.ft[s.f[side][i]];
            for (int j = 0; j < L1; ++j)
                a[j] += row[j];
        }
        const float* o = w.out[s.bucket] + side * L1;
        float        t = 0;
        for (int j = 0; j < L1; ++j)
        {
            const float c = std::min(1.f, std::max(0.f, a[j]));
            t += c * c * o[j];
        }
        y += t;
    }
    return y;
}

static void backward(const Params& w, const Sample& s, float acc[2][L1], float gy, Params& g) {
    g.outBias[s.bucket] += gy;
    for (int side = 0; side < 2; ++side)
    {
        const float *o = w.out[s.bucket] + side * L1, *a = acc[side];
        float*       go = g.out[s.bucket] + side * L1;
        float        ga[L1];
        for (int j = 0; j < L1; ++j)
        {
            const float c = std::min(1.f, std::max(0.f, a[j]));
            go[j] += gy * c * c;
            ga[j] = a[j] > 0 && a[j] < 1 ? gy * 2 * c * o[j] : 0;
        }
        for (int i = 0; i <= s.n; ++i)
        {
            float* row = g.ft[i < s.n ? s.f[side][i] : INPUTS];
            for (int j = 0; j < L1; ++j)
                row[j] += ga[j];
        }
    }
}

static void parallel(int threads, const std::function<void(int)>& f) {
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back(f, t);
    for (auto& t : pool)
        t.join();
}

static bool read_file(const std::string& path, std::vector<Record>& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const std::size_t n = std::size_t(std::ftell(f)) / sizeof(Record), old = out.size();
    std::rewind(f);
    out.resize(old + n);
    const bool ok = std::fread(out.data() + old, sizeof(Record), n, f) == n;
    std::fclose(f);
    return ok;
}

struct Trainer {
    std::unique_ptr<Net[]>    nets{new Net[2]()};
    std::vector<Params>       grads;
    int                       threads;
    float                     lr, lambda;

    void init() {
        std::mt19937_64                       rng(1);
        std::uniform_real_distribution<float> u(-1, 1);
        for (int p = 0; p < 2; ++p)
        {
            Params& w = nets[p].w;
            for (auto& row : w.ft)
                for (float& x : row)
                    x = 0.05f * u(rng);
            for (float& x : w.ft[INPUTS])
                x = 0.3f;
            for (auto& row : w.out)
                for (float& x : row)
                    x = 0.03f * u(rng);
        }
    }

    // One Adam step. Returns the summed loss of the batch.
    double step(Net& net, const std::vector<Record>& data, const std::uint32_t* idx, float rate) {
        std::vector<double> loss(threads);
        parallel(threads, [&](int t) {
            Params& g = grads[t];
            std::memset(&g, 0, sizeof(g));
            alignas(64) float acc[2][L1];
            Sample            s;
            for (int i = BATCH / threads * t,
                     e = t == threads - 1 ? BATCH : BATCH / threads * (t + 1);
                 i < e; ++i)
            {
                decode(data[idx[i]], s, lambda);
                const float p = sigmoid(forward(net.w, s, acc)), d = p - s.target;
                loss[t] += d * d;
                backward(net.w, s, acc, 2 * d * p * (1 - p) / BATCH, g);
            }
        });
        ++net.step;
        const float b1 = 0.9f, b2 = 0.999f, limit = 127.f / QB;
        const float c1 = float(1 / (1 - std::pow(double(b1), double(net.step))));
        const float c2 = float(1 / (1 - std::pow(double(b2), double(net.step))));
        parallel(threads, [&](int t) {
            float *w = &net.w.ft[0][0], *m = &net.m.ft[0][0], *v = &net.v.ft[0][0];
            const std::size_t from = PARAMS * t / threads, to = PARAMS * (t + 1) / threads;
            float*            sum = &grads[0].ft[0][0];
            for (int k = 1; k < threads; ++k)
            {
                const float* g = &grads[k].ft[0][0];
                for (std::size_t i = from; i < to; ++i)
                    sum[i] += g[i];
            }
            for (std::size_t i = from; i < to; ++i)
            {
                m[i] = b1 * m[i] + (1 - b1) * sum[i];
                v[i] = b2 * v[i] + (1 - b2) * sum[i] * sum[i];
                w[i] = std::min(limit, std::max(-limit, w[i] - rate * m[i] * c1
                                                                 / (std::sqrt(v[i] * c2) + 1e-8f)));
            }
        });
        return std::accumulate(loss.begin(), loss.end(), 0.0);
    }

    void validate(const std::vector<Record>& data, const char* label) {
        std::vector<double> a(4 * threads), n(4 * threads);
        parallel(threads, [&](int t) {
            alignas(64) float acc[2][L1];
            Sample            s;
            for (std::size_t i = t; i < data.size(); i += threads)
            {
                decode(data[i], s, lambda);
                const float p = sigmoid(forward(nets[data[i].dropped].w, s, acc));
                const int   k = 4 * t + 2 * data[i].dropped;
                a[k] += (p - s.score) * (p - s.score), n[k] += 1;
                if (data[i].result != 3)
                    a[k + 1] += (p - s.result) * (p - s.result), n[k + 1] += 1;
            }
        });
        double x[4] = {}, y[4] = {};
        for (int i = 0; i < 4 * threads; ++i)
            x[i % 4] += a[i], y[i % 4] += n[i];
        std::printf("%s validation 8x8 score %.5f result %.5f 6x6 score %.5f result %.5f\n", label,
                    x[0] / y[0], x[1] / y[1], x[2] / y[2], x[3] / y[3]);
        std::fflush(stdout);
    }

    bool save_net(const std::string& path) {
        const std::string tmp = path + ".tmp";
        FILE*             f   = std::fopen(tmp.c_str(), "wb");
        if (!f)
            return false;
        const std::int32_t head[4] = {0x54444E32, L1, INPUTS, BUCKETS};
        std::fwrite(head, 4, 4, f);
        auto put16 = [&](const float* x, std::size_t n, int q) {
            for (std::size_t i = 0; i < n; ++i)
            {
                const std::int16_t z = std::int16_t(std::lrintf(x[i] * q));
                std::fwrite(&z, 2, 1, f);
            }
        };
        for (int p = 0; p < 2; ++p)
        {
            const Params& w = nets[p].w;
            put16(&w.ft[0][0], (INPUTS + 1) * L1, QA);
            put16(&w.out[0][0], BUCKETS * 2 * L1, QB);
            for (float x : w.outBias)
            {
                const std::int32_t z = std::int32_t(std::lrintf(x * QA * QB));
                std::fwrite(&z, 4, 1, f);
            }
        }
        const bool ok = !std::ferror(f);
        return std::fclose(f) == 0 && ok && std::rename(tmp.c_str(), path.c_str()) == 0;
    }

    struct Head {
        std::uint64_t magic = 0x5444535441544531ULL, plan = 0, done = 0;
    };

    bool save_state(const std::string& path, Head h) {
        const std::string tmp = path + ".tmp";
        FILE*             f   = std::fopen(tmp.c_str(), "wb");
        if (!f)
            return false;
        const bool ok = std::fwrite(&h, sizeof(h), 1, f) == 1
                     && std::fwrite(nets.get(), sizeof(Net), 2, f) == 2;
        return std::fclose(f) == 0 && ok && std::rename(tmp.c_str(), path.c_str()) == 0;
    }

    std::uint64_t load_state(const std::string& path, std::uint64_t plan) {
        Head  h, want;
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f)
            return 0;
        const bool ok = std::fread(&h, sizeof(h), 1, f) == 1 && h.magic == want.magic
                     && h.plan == plan && std::fread(nets.get(), sizeof(Net), 2, f) == 2;
        std::fclose(f);
        if (!ok)
        {
            nets.reset(new Net[2]());
            init();
            return 0;
        }
        return h.done;
    }
};

static double env(const char* name, double fallback) {
    const char* s = std::getenv(name);
    return s && *s ? std::atof(s) : fallback;
}

int main(int argc, char** argv) {
    if (argc < 5)
    {
        std::fprintf(stderr, "usage: train <out.net> <passes> <validation file> <data files...>\n");
        return 1;
    }
    const std::string        out    = argv[1];
    const int                passes = std::atoi(argv[2]);
    std::vector<std::string> files(argv + 4, argv + argc);
    std::vector<Record>      held;
    if (!read_file(argv[3], held))
        return std::fprintf(stderr, "cannot read %s\n", argv[3]), 1;

    Trainer t;
    t.threads = std::min(BATCH, std::max(1, int(env("THREADS", std::thread::hardware_concurrency()))));
    t.lr      = float(env("LR", 0.001));
    t.lambda  = float(env("LAMBDA", 0.7));
    t.grads.resize(t.threads);
    t.init();

    const std::size_t per     = std::max(1, int(env("BUFFER_FILES", 12)));
    const std::size_t buffers = (files.size() + per - 1) / per, total = buffers * passes;

    // A saved state only counts for exactly the same files and settings
    std::uint64_t plan = 1469598103934665603ULL;
    auto          mix  = [&](const std::string& s) {
        for (unsigned char c : s + "|")
            plan = (plan ^ c) * 1099511628211ULL;
    };
    for (auto& f : files)
        mix(f);
    mix(std::to_string(passes) + "," + std::to_string(per) + "," + std::to_string(t.lr) + ","
        + std::to_string(t.lambda));

    const std::string state = out + ".state";
    std::size_t       done  = t.load_state(state, plan);
    std::printf("files %zu buffers %zu threads %d %s %zu\n", files.size(), total, t.threads,
                done ? "resuming after buffer" : "starting at", done);
    const auto t0 = std::chrono::steady_clock::now();

    for (; done < total; ++done)
    {
        std::vector<std::string> order = files;
        std::mt19937_64          passRng(1000 + done / buffers), rng(5000 + done);
        std::shuffle(order.begin(), order.end(), passRng);

        std::vector<Record> data;
        for (std::size_t i = done % buffers * per; i < std::min(order.size(), (done % buffers + 1) * per); ++i)
            if (!read_file(order[i], data))
                return std::fprintf(stderr, "cannot read %s\n", order[i].c_str()), 1;

        double loss = 0, count = 0;
        for (int phase = 0; phase < 2; ++phase)
        {
            std::vector<std::uint32_t> idx;
            for (std::size_t i = 0; i < data.size(); ++i)
                if (data[i].dropped == phase)
                    idx.push_back(std::uint32_t(i));
            std::shuffle(idx.begin(), idx.end(), rng);
            const std::size_t batches = idx.size() / BATCH;
            for (std::size_t b = 0; b < batches; ++b)
            {
                const double progress = (double(done) + double(b) / double(batches)) / double(total);
                const double warm     = std::min(1.0, double(t.nets[phase].step + 1) / 200);
                const double rate = t.lr * warm * (0.02 + 0.98 * 0.5 * (1 + std::cos(M_PI * progress)));
                loss += t.step(t.nets[phase], data, idx.data() + b * BATCH, float(rate));
                count += BATCH;
            }
        }
        if (!t.save_state(state, {Trainer::Head{}.magic, plan, done + 1}))
            return std::fprintf(stderr, "cannot write %s\n", state.c_str()), 1;
        const double secs =
          std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        char label[96];
        std::snprintf(label, sizeof(label), "buffer %zu/%zu %.0fs loss %.5f", done + 1, total, secs,
                      count ? loss / count : 0.0);
        t.validate(held, label);
    }
    if (!t.save_net(out))
        return std::fprintf(stderr, "cannot write %s\n", out.c_str()), 1;
    std::remove(state.c_str());
    return 0;
}
