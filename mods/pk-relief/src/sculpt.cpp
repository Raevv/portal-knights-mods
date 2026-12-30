#include "sculpt.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <complex>
#include <cstring>
#include <map>
#include <numeric>
#include <queue>
#include <sstream>

namespace {
constexpr double kPi = 3.14159265358979323846;
using Values = std::vector<double>;
struct Image {
    int w = 0, h = 0; Values v;
    Image() = default;
    Image(int w, int h, double value = 0) : w(w), h(h), v((size_t)w * h, value) {}
    double* row(int y) { return v.data() + (size_t)y * w; }
    const double* row(int y) const { return v.data() + (size_t)y * w; }
    double& at(int x, int y) { return v[(size_t)y * w + x]; }
    double at(int x, int y) const { return v[(size_t)y * w + x]; }
    size_t size() const { return v.size(); }
};
using Mask = std::vector<uint8_t>; using Labels = std::vector<int>;
struct Stopped {};
thread_local const std::atomic<bool>* t_stop = nullptr;
void Check() { if (*t_stop) throw Stopped{}; }

int Mod(int a, int n) { a %= n; return a < 0 ? a + n : a; }
double Clip(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
double Step(double a, double b, double x) { const double t = Clip((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
template <class F> Image Map(const Image& a, F f) { Image o(a.w, a.h); for (size_t i = 0; i < a.size(); ++i) o.v[i] = f(a.v[i]); return o; }
template <class F> Image Map(const Image& a, const Image& b, F f) { Image o(a.w, a.h); for (size_t i = 0; i < a.size(); ++i) o.v[i] = f(a.v[i], b.v[i]); return o; }

double Percentile(Values v, double q) {
    const double at = q / 100 * (double)(v.size() - 1); const size_t i = (size_t)at;
    std::nth_element(v.begin(), v.begin() + i, v.end());
    const double a = v[i], b = i + 1 < v.size() ? *std::min_element(v.begin() + i + 1, v.end()) : a;
    return a + (b - a) * (at - (double)i);
}
double Deviation(const Values& v) {
    const double m = std::accumulate(v.begin(), v.end(), 0.0) / v.size(); double s = 0; for (double x : v) s += (x - m) * (x - m);
    return std::sqrt(s / v.size());
}

Image Transposed(const Image& a) {
    Image o(a.h, a.w); constexpr int B = 16;
    for (int y0 = 0; y0 < a.h; y0 += B) for (int x0 = 0; x0 < a.w; x0 += B)
        for (int y = y0; y < std::min(y0 + B, a.h); ++y) for (int x = x0; x < std::min(x0 + B, a.w); ++x) o.v[(size_t)x * a.h + y] = a.v[(size_t)y * a.w + x];
    return o;
}
// What is beyond the edges: the texture repeats, or a mirror (for the pictures already repeated 3 times).
enum class Edge { Wrap, Mirror };
int Beyond(int i, int n, Edge e) { if (e == Edge::Wrap) return Mod(i, n); i = Mod(i, 2 * n); return i < n ? i : 2 * n - 1 - i; }

Image BlurRows(const Image& a, double s, Edge e) {
    const int r = (int)(4 * s + 0.5); Values k(r + 1); double sum = 0;
    for (int i = 0; i <= r; ++i) { k[i] = std::exp(-0.5 * i * i / (s * s)); sum += i ? 2 * k[i] : k[i]; }
    for (double& x : k) x /= sum;
    Image o(a.w, a.h); Values line(a.w + 2 * r);
    for (int y = 0; y < a.h; ++y) {
        const double* p = a.row(y); double* __restrict d = o.row(y);
        for (int x = -r; x < a.w + r; ++x) line[x + r] = p[x >= 0 && x < a.w ? x : Beyond(x, a.w, e)];
        const double* c = line.data() + r;
        for (int x = 0; x < a.w; ++x) d[x] = c[x] * k[0];
        for (int i = 1; i <= r; ++i) { const double w = k[i], *l = c - i, *q = c + i; for (int x = 0; x < a.w; ++x) d[x] += (l[x] + q[x]) * w; }
    }
    return o;
}
Image Blur(const Image& a, double s, Edge e = Edge::Wrap) { Check(); return Transposed(BlurRows(Transposed(BlurRows(a, s, e)), s, e)); }

Image HighestInRows(const Image& a, int size, Edge e) {
    const int r = size / 2; Image o(a.w, a.h); Values line(a.w + 2 * r); std::vector<int> best(line.size());
    for (int y = 0; y < a.h; ++y) {
        for (int x = -r; x < a.w + r; ++x) line[x + r] = a.at(Beyond(x, a.w, e), y);
        int first = 0, last = 0;                             // indexes of falling values
        for (int i = 0; i < (int)line.size(); ++i) {
            while (last > first && line[best[last - 1]] <= line[i]) --last;
            best[last++] = i;
            if (best[first] < i - 2 * r) ++first;
            if (i >= 2 * r) o.at(i - 2 * r, y) = line[best[first]];
        }
    }
    return o;
}
Image Highest(const Image& a, int size, Edge e = Edge::Wrap) { return Transposed(HighestInRows(Transposed(HighestInRows(a, size, e)), size, e)); }

Image Repeated(const Image& a) {                             // 3 x 3 times
    Image o(a.w * 3, a.h * 3);
    for (int y = 0; y < o.h; ++y) for (int k = 0; k < 3; ++k) memcpy(o.row(y) + k * a.w, a.row(y % a.h), a.w * sizeof(double));
    return o;
}
Image Middle(const Image& a) { Image o(a.w / 3, a.h / 3); for (int y = 0; y < o.h; ++y) memcpy(o.row(y), a.row(y + o.h) + o.w, o.w * sizeof(double)); return o; }

// ---- Integration of the slopes, with a Fourier transform of any size ----
struct Fourier {
    using C = std::complex<double>; int n; std::vector<C> turn, spare; std::vector<int> primes;
    explicit Fourier(int n) : n(n), turn(n), spare(n) {
        for (int i = 0; i < n; ++i) turn[i] = std::polar(1.0, -2 * kPi * i / n);
        for (int m = n, p = 2; m > 1;) if (m % p == 0) { primes.push_back(p); m /= p; } else ++p;
    }
    void Part(const C* in, C* out, int count, int stride, size_t level) {
        if (count == 1) { *out = *in; return; }
        const int p = primes[level], m = count / p; C t[64];
        for (int k = 0; k < p; ++k) Part(in + (size_t)k * stride, out + (size_t)k * m, m, stride * p, level + 1);
        for (int i = 0; i < m; ++i) {
            for (int k = 0; k < p; ++k) t[k] = Mul(out[(size_t)k * m + i], turn[(size_t)k * i * stride % n]);
            if (p == 2) { out[i] = t[0] + t[1]; out[m + i] = t[0] - t[1]; continue; }
            for (int j = 0; j < p; ++j) { C s = t[0]; for (int k = 1; k < p; ++k) s += Mul(t[k], turn[(size_t)((j * k) % p) * (n / p)]); out[(size_t)j * m + i] = s; }
        }
    }
    static C Mul(C a, C b) { return {a.real() * b.real() - a.imag() * b.imag(), a.real() * b.imag() + a.imag() * b.real()}; }
    void Run(C* line) { Part(line, spare.data(), n, 1, 0); memcpy(line, spare.data(), n * sizeof(C)); }
    void Square(std::vector<C>& v) {                         // rows, then columns
        for (int pass = 0; pass < 2; ++pass) {
            for (int y = 0; y < n; ++y) Run(&v[(size_t)y * n]);
            for (int y = 0; y < n; ++y) for (int x = 0; x < y; ++x) std::swap(v[(size_t)y * n + x], v[(size_t)x * n + y]);
        }
    }
};
struct Slopes { Image x, y; };

// Repeating surface whose slopes are the closest to these ones (least squares), in pixels.
Image Integrated(const Slopes& s) {
    Check(); using C = std::complex<double>; const int n = s.x.w; Fourier f(n);
    std::vector<C> z(s.x.size()); for (size_t i = 0; i < z.size(); ++i) z[i] = {s.x.v[i], s.y.v[i]};
    f.Square(z);
    std::vector<C> o(z.size());
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const double fx = (double)(x < (n + 1) / 2 ? x : x - n) / n, fy = (double)(y < (n + 1) / 2 ? y : y - n) / n;
        const C a = z[(size_t)y * n + x], b = std::conj(z[(size_t)((n - y) % n) * n + (n - x) % n]);
        const C gx = (a + b) * 0.5, gy = Fourier::Mul(a - b, C(0, -0.5));              // both were transformed at once
        const double wx = 2 * kPi * fx, wy = 2 * kPi * fy, d = wx * wx + wy * wy;
        if (d == 0) continue;                                // the mean height is free
        // The last frequencies only hold the noise of the texture compression.
        const double keep = 0.5 + 0.5 * std::cos(kPi * Clip((std::max(std::fabs(fx), std::fabs(fy)) - 0.3) / 0.2, 0, 1));
        o[(size_t)y * n + x] = std::conj((Fourier::Mul(C(0, -wx), gx) + Fourier::Mul(C(0, -wy), gy)) * (keep / d));     // conj: backwards transform
    }
    f.Square(o);
    Image r(n, n); for (size_t i = 0; i < o.size(); ++i) r.v[i] = o[i].real() / ((double)n * n);
    return r;
}

// ---- Noise removal that keeps the edges (total variation, Chambolle 2004) ----
Image Denoised(const Image& a, double weight) {
    const int w = a.w, h = a.h; const size_t n = a.size();
    std::vector<float> in(n), out(n), px(n, 0.0f), py(n, 0.0f), len(w); for (size_t i = 0; i < n; ++i) in[i] = (float)a.v[i];
    const float tau = 0.25f, k = (float)(0.25 / weight); double first = 0, before = 0;
    for (int i = 0; i < 200; ++i) {
        if (i % 8 == 0) Check();
        double e = 0;
        auto fill = [&](int y) {
            const float *__restrict s = &in[(size_t)y * w], *__restrict p = &px[(size_t)y * w], *__restrict q = &py[(size_t)y * w], *__restrict r = y ? q - w : nullptr; float* __restrict o = &out[(size_t)y * w];
            if (i == 0) { memcpy(o, s, w * sizeof(float)); return; }
            for (int x = 0; x < w; ++x) o[x] = -p[x] - q[x];
            for (int x = 1; x < w; ++x) o[x] += p[x - 1];
            if (r) for (int x = 0; x < w; ++x) o[x] += r[x];
            float sum = 0; for (int x = 0; x < w; ++x) sum += o[x] * o[x];
            e += sum;
            for (int x = 0; x < w; ++x) o[x] += s[x];
        };
        fill(0);
        for (int y = 0; y < h; ++y) {
            if (y + 1 < h) fill(y + 1);
            const float *__restrict o = &out[(size_t)y * w], *__restrict below = y + 1 < h ? o + w : o; float *__restrict p = &px[(size_t)y * w], *__restrict q = &py[(size_t)y * w], *__restrict l = len.data();
            for (int x = 0; x + 1 < w; ++x) { const float gx = o[x + 1] - o[x], gy = below[x] - o[x], g = std::sqrt(gx * gx + gy * gy), d = 1 / (1 + g * k); l[x] = g; p[x] = (p[x] - tau * gx) * d; q[x] = (q[x] - tau * gy) * d; }
            { const int x = w - 1; const float gy = below[x] - o[x], g = std::fabs(gy), d = 1 / (1 + g * k); l[x] = g; p[x] *= d; q[x] = (q[x] - tau * gy) * d; }
            float sum = 0; for (int x = 0; x < w; ++x) sum += l[x];
            e += weight * sum;
        }
        e /= (double)n;
        if (i == 0) first = e; else if (std::fabs(before - e) < 2e-4 * first) break;
        before = e;
    }
    Image r(w, h); for (size_t i = 0; i < n; ++i) r.v[i] = out[i];
    return r;
}
Image Clean(const Image& a, double weight) {                 // of a repeating picture
    constexpr int P = 24; Image b(a.w + 2 * P, a.h + 2 * P);
    for (int y = 0; y < b.h; ++y) for (int x = 0; x < b.w; ++x) b.at(x, y) = a.at(Mod(x - P, a.w), Mod(y - P, a.h));
    b = Denoised(b, weight); Image o(a.w, a.h);
    for (int y = 0; y < o.h; ++y) memcpy(o.row(y), b.row(y + P) + P, o.w * sizeof(double));
    return o;
}

// ---- Shapes ----
// Numbers the areas (neighbors by a side), in reading order from 1.
int Numbered(const Mask& m, int w, int h, Labels& out) {
    out.assign(m.size(), 0); std::vector<int> parent(1, 0);
    auto root = [&](int i) { while (parent[i] != i) i = parent[i] = parent[parent[i]]; return i; };
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const size_t i = (size_t)y * w + x; if (!m[i]) continue;
        const int a = x ? out[i - 1] : 0, b = y ? out[i - w] : 0;
        if (!a && !b) { out[i] = (int)parent.size(); parent.push_back(out[i]); continue; }
        if (a && b) { const int p = root(a), q = root(b); parent[std::max(p, q)] = std::min(p, q); out[i] = std::min(p, q); } else out[i] = a ? a : b;
    }
    std::vector<int> name(parent.size(), 0); int n = 0;
    for (int& l : out) if (l) { int& k = name[root(l)]; if (!k) k = ++n; l = k; }
    return n;
}
// Distance to the nearest pixel that is not in the mask.
Image Distance(const Mask& m, int w, int h) {
    constexpr double far1 = 1e12; Image d(w, h); for (size_t i = 0; i < m.size(); ++i) d.v[i] = m[i] ? far1 : 0;
    auto rows = [](Image& a) {
        std::vector<int> v(a.w); Values z(a.w + 1), f(a.w);
        for (int y = 0; y < a.h; ++y) {
            double* p = a.row(y); std::copy(p, p + a.w, f.begin()); int k = 0; v[0] = 0; z[0] = -DBL_MAX; z[1] = DBL_MAX;
            for (int q = 1; q < a.w; ++q) {
                double s;
                do { const int r = v[k]; s = ((f[q] + (double)q * q) - (f[r] + (double)r * r)) / (2.0 * (q - r)); } while (s <= z[k] && --k >= 0);
                ++k; v[k] = q; z[k] = s; z[k + 1] = DBL_MAX;
            }
            k = 0;
            for (int q = 0; q < a.w; ++q) { while (z[k + 1] < q) ++k; const double e = q - v[k]; p[q] = e * e + f[v[k]]; }
        }
    };
    rows(d); d = Transposed(d); rows(d); d = Transposed(d);
    for (double& x : d.v) x = std::sqrt(x);
    return d;
}
Mask Shrunk(const Mask& m, int w, int h, bool grow) {        // by one pixel, or grown; nothing outside
    Mask o(m.size());
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const size_t i = (size_t)y * w + x; const int a = x ? m[i - 1] : 0, b = x + 1 < w ? m[i + 1] : 0, c = y ? m[i - w] : 0, d = y + 1 < h ? m[i + w] : 0;
        o[i] = grow ? m[i] | a | b | c | d : m[i] & a & b & c & d;
    }
    return o;
}
void FillHoles(Mask& m, int w, int h) {
    Mask out(m.size(), 0); std::vector<size_t> todo;
    auto visit = [&](size_t i) { if (!m[i] && !out[i]) { out[i] = 1; todo.push_back(i); } };
    for (int x = 0; x < w; ++x) { visit(x); visit((size_t)(h - 1) * w + x); }
    for (int y = 0; y < h; ++y) { visit((size_t)y * w); visit((size_t)y * w + w - 1); }
    while (!todo.empty()) {
        const size_t i = todo.back(); todo.pop_back(); const int x = (int)(i % w), y = (int)(i / w);
        if (x) visit(i - 1); if (x + 1 < w) visit(i + 1); if (y) visit(i - w); if (y + 1 < h) visit(i + w);
    }
    for (size_t i = 0; i < m.size(); ++i) m[i] = !out[i];
}
// The areas grow from the seeds, lowest places first, until they meet.
void Flood(const Image& land, Labels& l) {
    Check(); struct Drop { double level; int age, at; bool operator<(const Drop& o) const { return level != o.level ? level > o.level : age > o.age; } };
    std::priority_queue<Drop> q; int age = 0; const int w = land.w, h = land.h;
    for (size_t i = 0; i < l.size(); ++i) if (l[i]) q.push({land.v[i], 0, (int)i});
    while (!q.empty()) {
        const int i = q.top().at, x = i % w, y = i / w; q.pop();
        auto go = [&](int j) { if (!l[j]) { l[j] = l[i]; q.push({land.v[j], ++age, j}); } };
        if (y) go(i - w); if (x) go(i - 1); if (x + 1 < w) go(i + 1); if (y + 1 < h) go(i + w);
    }
}
// The cuts between areas: mean height of the ridge along each of them.
struct Cuts {
    struct Cut { double sum = 0; int count = 0; double mean() const { return sum / count; } };
    std::map<std::pair<int, int>, Cut> all;
    Cuts(const Labels& l, const Image& ridge) {
        const int w = ridge.w, h = ridge.h;
        auto add = [&](size_t i, size_t j) { if (l[i] != l[j]) { Cut& c = all[std::minmax(l[i], l[j])]; c.sum += std::max(ridge.v[i], ridge.v[j]); ++c.count; } };
        for (int y = 1; y < h; ++y) for (int x = 0; x < w; ++x) add((size_t)y * w + x, (size_t)(y - 1) * w + x);
        for (int y = 0; y < h; ++y) for (int x = 1; x < w; ++x) add((size_t)y * w + x, (size_t)y * w + x - 1);
    }
    template <class F> void Rename(F name) {
        std::map<std::pair<int, int>, Cut> now;
        for (auto& c : all) { const int a = name(c.first.first), b = name(c.first.second); if (a != b) { Cut& n = now[std::minmax(a, b)]; n.sum += c.second.sum; n.count += c.second.count; } }
        all.swap(now);
    }
};

// ---- Recipes ----
Image Finished(Image h, double sink = 0.6, double low = 0.4, double high = 99.6) {
    const double lo = Percentile(h.v, low), hi = Percentile(h.v, high), range = std::max(hi - lo, 1e-6);
    for (double& x : h.v) x = Clip((x - lo) / range, 0, 1);
    const double middle = Clip(Percentile(h.v, 50), 0.02, 0.98);
    if (middle < sink) { const double p = std::max(std::log(sink) / std::log(middle), 0.45); for (double& x : h.v) x = std::pow(x, p); }     // a few stones on a flat ground: the ground must stay near the surface
    return h;
}
// Brings the tops to the same level: the deepest gaps then have the same depth everywhere.
Image Leveled(const Image& a, double px, double pull, double reach) {
    const double r = std::max(px * reach, 6.0); const Image top = Blur(Highest(Blur(a, 1.2), (int)r | 1), r * 0.45);
    const double mean = std::accumulate(top.v.begin(), top.v.end(), 0.0) / top.size();
    return Map(a, top, [&](double x, double t) { return x - pull * (t - mean); });
}
// No wall steeper than this (height per pixel): a wall of one pixel smears into a fringe. The rims go down, the ground does not go
// up: the wall keeps the color of the stone.
Image Softened(Image h, double steep) {
    const int w = h.w, n = h.h; const double s1 = steep, s2 = steep * 1.4142; Image now(w, n); Values a(w + 2), b(w + 2), c(w + 2);
    auto line = [&](Values& o, int y) { const double* p = h.row(Mod(y, n)); memcpy(&o[1], p, w * sizeof(double)); o[0] = p[w - 1]; o[w + 1] = p[0]; };
    for (int k = 0; k < 80; ++k) {
        Check(); double most = 0;
        line(a, -1); line(b, 0);
        for (int y = 0; y < n; ++y) {
            line(c, y + 1);
            const double *__restrict u = a.data() + 1, *__restrict m = b.data() + 1, *__restrict d = c.data() + 1; double* __restrict o = now.row(y);
            for (int x = 0; x < w; ++x) {
                const double side = std::min(std::min(m[x - 1], m[x + 1]), std::min(u[x], d[x])) + s1, corner = std::min(std::min(u[x - 1], u[x + 1]), std::min(d[x - 1], d[x + 1])) + s2;
                o[x] = std::min(m[x], std::min(side, corner));
            }
            for (int x = 0; x < w; ++x) most = std::max(most, m[x] - o[x]);
            a.swap(b); b.swap(c);
        }
        if (most < 1e-4) break;
        h.v.swap(now.v);
    }
    return Blur(h, 0.8);
}

Slopes Read(const std::vector<uint8_t>& bc3, int size) {
    Slopes s{Image(size, size), Image(size, size)};
    for (int by = 0; by < size / 4; ++by) for (int bx = 0; bx < size / 4; ++bx) {
        const uint8_t* p = &bc3[((size_t)by * (size / 4) + bx) * 16]; double alpha[8] = {(double)p[0], (double)p[1]}, green[4];
        for (int i = 1; i < 7; ++i) alpha[i + 1] = p[0] > p[1] ? ((7 - i) * p[0] + i * p[1]) / 7.0 : i < 5 ? ((5 - i) * p[0] + i * p[1]) / 5.0 : i == 5 ? 0 : 255;
        uint64_t bits = 0; for (int i = 0; i < 6; ++i) bits |= (uint64_t)p[2 + i] << (8 * i);
        green[0] = (((p[8] | p[9] << 8) >> 5) & 63) * 255 / 63.0; green[1] = (((p[10] | p[11] << 8) >> 5) & 63) * 255 / 63.0;
        green[2] = (2 * green[0] + green[1]) / 3; green[3] = (green[0] + 2 * green[1]) / 3;
        const uint32_t which = p[12] | p[13] << 8 | p[14] << 16 | (uint32_t)p[15] << 24;
        for (int k = 0; k < 16; ++k) {
            auto part = [](double v) { return std::floor(v * 257 + 0.5) / 257 / 127.5 - 1; };
            const double x = part(alpha[(bits >> (3 * k)) & 7]), y = part(green[(which >> (2 * k)) & 3]), z = std::sqrt(Clip(1 - x * x - y * y, 0, 1)), len = std::sqrt(x * x + y * y + z * z), nz = std::max(z / len, 0.12);
            // Height change per pixel to the right and downwards. The normal's y points up, rows go down.
            s.x.at(bx * 4 + k % 4, by * 4 + k / 4) = -(x / len) / nz; s.y.at(bx * 4 + k % 4, by * 4 + k / 4) = (y / len) / nz;
        }
    }
    return s;
}
Image Channel(const std::vector<uint8_t>& rgba, int size, int c) { Image o(size, size); for (size_t i = 0; i < o.size(); ++i) o.v[i] = rgba[i * 4 + c]; return o; }
// Where the surface folds inwards.
Image Fold(const Slopes& s) {
    const int w = s.x.w, h = s.x.h; Image o(w, h);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) o.at(x, y) = (s.x.at((x + 1) % w, y) - s.x.at(Mod(x - 1, w), y) + s.y.at(x, (y + 1) % h) - s.y.at(x, Mod(y - 1, h))) / 2;
    return o;
}

Image Surface(const Slopes& s, double px, const Recipe& r) {
    const Image a = Clean(Integrated(s), r.grain), big = Blur(a, px * 0.11);
    return Finished(Leveled(Map(a, big, [&](double x, double b) { return b + r.boost * (x - b); }), px, r.pull, r.reach), r.sink);
}

// Separate pieces: one level each, their own facets on top, steep sides, and a flat bottom between them. "mask": 3 x 3 times.
Image Pieces(const Mask& mask, const Image& a, double px, double wall, double spread, double floor1) {
    const Image a3 = Repeated(a); const int w = a3.w, h = a3.h; Labels lab; const int n = Numbered(mask, w, h, lab);
    struct Sum { double c = 0, x = 0, y = 0, a = 0, xx = 0, yy = 0, xa = 0, ya = 0; }; std::vector<Sum> sum(n);
    // Remove from each piece the slope it got from the drift of the integration.
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { const int l = lab[(size_t)y * w + x]; if (l) { Sum& k = sum[l - 1]; k.c++; k.x += x; k.y += y; k.a += a3.at(x, y); } }
    for (Sum& k : sum) { k.x /= k.c; k.y /= k.c; k.a /= k.c; }
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { const int l = lab[(size_t)y * w + x]; if (l) { Sum& k = sum[l - 1]; const double dx = x - k.x, dy = y - k.y, da = a3.at(x, y) - k.a; k.xx += dx * dx; k.yy += dy * dy; k.xa += dx * da; k.ya += dy * da; } }
    std::vector<int> order(n); std::iota(order.begin(), order.end(), 0); std::stable_sort(order.begin(), order.end(), [&](int i, int j) { return sum[i].a < sum[j].a; });
    Values level(n); for (int i = 0; i < n; ++i) level[order[i]] = 1 - spread * (1 - (double)i / std::max(n - 1, 1));
    const Image dist = Blur(Distance(mask, w, h), 0.7, Edge::Mirror); Image out(w, h, floor1);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const int l = lab[(size_t)y * w + x]; if (!l) continue;
        const Sum& k = sum[l - 1]; const double dx = x - k.x, dy = y - k.y, facet = a3.at(x, y) - k.a - k.xa / std::max(k.xx, k.c) * dx - k.ya / std::max(k.yy, k.c) * dy;
        const double top = level[l - 1] + Clip(facet / px, -0.05, 0.03) * 3, d = dist.at(x, y), side = 0.75 * Step(0, wall, d) + 0.25 * Step(wall * 0.6, wall * 2.6, d);
        out.at(x, y) = floor1 + (top - floor1) * side;
    }
    return Middle(Blur(out, 0.6, Edge::Mirror));
}

double Otsu(const Image& a) {                                // the value that best separates dark from bright
    const auto [lo1, hi1] = std::minmax_element(a.v.begin(), a.v.end()); const double lo = *lo1, hi = *hi1; constexpr int B = 256; double count[B] = {}, mid[B];
    if (hi <= lo) return lo;
    for (double x : a.v) count[std::min((int)((x - lo) / (hi - lo) * B), B - 1)]++;
    double all = 0, total = 0; for (int i = 0; i < B; ++i) { mid[i] = lo + (hi - lo) * (i + 0.5) / B; all += count[i]; total += count[i] * mid[i]; }
    double n = 0, s = 0, best = -1; int at = 0;
    for (int i = 0; i < B - 1; ++i) { n += count[i]; s += count[i] * mid[i]; const double m = s / n - (total - s) / (all - n), v = n * (all - n) * m * m; if (v > best) { best = v; at = i; } }
    return mid[at];
}
Image Bricks(const Slopes& s, const Image& spec, double px) {
    const Image b = Blur(spec, 0.8); const double cut = Otsu(b); const Image b3 = Repeated(b); const int w = b3.w, h = b3.h;
    Mask m(b3.size()); for (size_t i = 0; i < m.size(); ++i) m[i] = b3.v[i] > cut;
    FillHoles(m, w, h); for (int i = 0; i < 4; ++i) m = Shrunk(m, w, h, i >= 2);
    Labels l; std::vector<int> size(Numbered(m, w, h, l) + 1); for (int k : l) ++size[k];
    for (size_t i = 0; i < m.size(); ++i) m[i] = m[i] && size[l[i]] > 60;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) m[(size_t)y * w + x] = m[(size_t)(h / 3 + y % (h / 3)) * w + w / 3 + x % (w / 3)];     // the middle one, 3 x 3 times
    return Finished(Pieces(m, Clean(Integrated(s), 0.5), px, 4.5, 0.22, 0.12), 0);
}

// Flat pieces that touch: the joints are where the surface folds inwards in a line.
Image Slabs(const Slopes& s, double px, const Recipe& r) {
    const Image fold = Blur(Fold(s), 0.9); const double strong = Percentile(fold.v, 99.3);
    const Image line = Repeated(Map(fold, [&](double x) { return Step(0.15, 0.7, x / strong); })); const int w = line.w, h = line.h;
    Mask m(line.size()); for (size_t i = 0; i < m.size(); ++i) m[i] = line.v[i] < 0.35;
    const Image room = Blur(Distance(m, w, h), 1.0, Edge::Mirror), top = Highest(room, r.seed, Edge::Mirror);
    for (size_t i = 0; i < m.size(); ++i) m[i] = room.v[i] == top.v[i] && room.v[i] > r.seed * 0.4;
    Labels l; const int n = Numbered(m, w, h, l);
    Flood(Map(line, room, [](double a, double b) { return a - 0.05 * std::min(b, 12.0); }), l);
    Cuts cuts(l, line); std::vector<int> parent(n + 1);
    for (int k = 0; k < 2000; ++k) {                         // a cut without a joint along it is a cut inside one piece
        std::vector<std::pair<double, std::pair<int, int>>> weak; for (auto& c : cuts.all) if (c.second.mean() < r.joint) weak.push_back({c.second.mean(), c.first});
        if (weak.empty()) break;
        std::stable_sort(weak.begin(), weak.end(), [](auto& a, auto& b) { return a.first < b.first; });
        weak.resize(std::max<size_t>(1, weak.size() / 6)); std::iota(parent.begin(), parent.end(), 0);
        for (auto& c : weak) { int a = c.second.first, b = c.second.second; while (parent[a] != a) a = parent[a]; while (parent[b] != b) b = parent[b]; parent[std::max(a, b)] = std::min(a, b); }
        for (size_t i = 0; i < parent.size(); ++i) parent[i] = parent[parent[i]];
        for (int& i : l) i = parent[i];
        cuts.Rename([&](int i) { return parent[i]; });
    }
    std::fill(m.begin(), m.end(), (uint8_t)1);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { const size_t i = (size_t)y * w + x; if ((x && l[i] != l[i - 1]) || (y && l[i] != l[i - w])) m[i] = 0; }
    Mask m2(m.size()); for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) m2[(size_t)y * w + x] = m[(size_t)(h / 3 + y % (h / 3)) * w + w / 3 + x % (w / 3)];
    return Finished(Pieces(m2, Clean(Integrated(s), 0.5), px, r.wall, 0.10, 0), 0);
}

// 3 x 3 sawn logs per block, dark holes and rough bark between them.
Image Logs(const std::vector<uint8_t>& color, int size) {
    Image lum(size, size); for (size_t i = 0; i < lum.size(); ++i) lum.v[i] = (color[i * 4] + color[i * 4 + 1] + color[i * 4 + 2]) / 3.0;
    lum = Blur(lum, 0.9); const Image g = Channel(color, size, 1), low = Blur(g, 3), rings = Map(Blur(Map(g, low, [](double a, double b) { return a - b; }), 0.7), [](double x) { return Clip(x / 14, -1, 1); });
    const double third = size / 3.0, p1 = Percentile(lum.v, 1), p16 = Percentile(lum.v, 16), p22 = Percentile(lum.v, 22), p42 = Percentile(lum.v, 42); Image o(size, size);
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        const double r = std::hypot(std::fmod(x + 0.5, third) - third / 2, std::fmod(y + 0.5, third) - third / 2) / (third / 2), v = lum.at(x, y), wood = Step(p22, p42, v);     // sawn wood is brighter than bark
        const double top = 1 - 0.30 * Step(0.62, 1.05, r) - 0.5 * Step(0.98, 1.22, r), between = 0.42 * Step(p1, p16, v);
        o.at(x, y) = between + (top + 0.05 * rings.at(x, y) - between) * wood;
    }
    return Finished(Blur(o, 0.7), 0);
}

Image Bark(const Slopes& s, const Image& spec, double px) {
    Image a = Clean(Integrated(s), 0.8), mean(a.w, 1);
    for (int y = 0; y < a.h; ++y) for (int x = 0; x < a.w; ++x) mean.v[x] += a.at(x, y) / a.h;
    const Image ridge = BlurRows(HighestInRows(mean, (int)(px / 3) | 1, Edge::Wrap), px / 9, Edge::Wrap);
    for (int y = 0; y < a.h; ++y) for (int x = 0; x < a.w; ++x) a.at(x, y) -= ridge.v[x];
    a = Finished(Leveled(a, px, 0.5, 0.35), 0);              // three logs side by side, all as high
    const Image cracks = Blur(Map(spec, Blur(spec, 6), [](double x, double b) { return x - b; }), 0.9); const double d = std::max(Deviation(cracks.v), 1e-6);
    return Finished(Map(a, cracks, [&](double x, double c) { return x + 0.13 * Clip(c / d, -1.6, 0.8); }), 0);
}
Image Straw(const Slopes& s, const Image& spec, double px) {
    const Image a = Finished(Leveled(Clean(Integrated(s), 0.8), px, 0.9, 0.2), 0), b = Finished(Blur(Map(spec, Blur(spec, 7), [](double x, double l) { return x - l; }), 0.9), 0, 3, 97);
    return Finished(Map(a, b, [](double x, double y) { return 0.55 * x + 0.45 * y; }), 0);
}

// Lumps with narrow, deep gaps, one level each with their facets. The gaps are the fine dark lines of the specular map, where the surface also folds inwards.
Image Coal(const Slopes& s, const Image& spec) {
    const Image raw = Integrated(s), low = Blur(spec, 5), fold = Blur(Fold(s), 0.7); Image gap(raw.w, raw.h);
    for (size_t i = 0; i < gap.size(); ++i) gap.v[i] = std::max(Step(2.5, 16, low.v[i] - spec.v[i]), 0.9 * Step(0.12, 0.7, fold.v[i]));
    const Image g3 = Repeated(Blur(gap, 0.7)); const int w = g3.w, h = g3.h;
    Mask m(g3.size()); for (size_t i = 0; i < m.size(); ++i) m[i] = g3.v[i] < 0.33;
    const Image room = Blur(Distance(m, w, h), 1.2, Edge::Mirror), top = Highest(room, 11, Edge::Mirror);
    for (size_t i = 0; i < m.size(); ++i) m[i] = room.v[i] == top.v[i] && room.v[i] > 2.2;
    Labels l; Numbered(m, w, h, l);
    Flood(Map(g3, room, [](double a, double b) { return a - 0.03 * std::min(b, 14.0); }), l);
    Cuts cuts(l, g3);
    for (int k = 0; k < 400 && !cuts.all.empty(); ++k) {     // a cut without a visible gap along it is a cut inside one lump: weakest first
        auto weak = std::min_element(cuts.all.begin(), cuts.all.end(), [](auto& a, auto& b) { return a.second.mean() < b.second.mean(); });
        if (weak->second.mean() > 0.40) break;
        const int to = weak->first.first, from = weak->first.second;
        for (int& i : l) if (i == from) i = to;
        cuts.Rename([&](int i) { return i == from ? to : i; });
    }
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { const size_t i = (size_t)y * w + x; m[i] = !((x && l[i] != l[i - 1]) || (y && l[i] != l[i - w])); }
    const Image dist = Middle(Blur(Distance(m, w, h), 0.8, Edge::Mirror));
    // Slow waves of the integration out, noise out, edges kept.
    const Image clean = Middle(Denoised(Repeated(Map(raw, Blur(raw, 40), [](double a, double b) { return a - b; })), 0.9)), c3 = Repeated(clean);
    std::map<int, Values> lump; for (int y = 0; y < clean.h; ++y) for (int x = 0; x < clean.w; ++x) lump[l[(size_t)(y + clean.h) * w + x + clean.w]];
    for (size_t i = 0; i < l.size(); ++i) { auto k = lump.find(l[i]); if (k != lump.end()) k->second.push_back(c3.v[i]); }
    Values tops; for (auto& k : lump) tops.push_back(Percentile(k.second, 85));
    const double p5 = Percentile(tops, 5), p90 = Percentile(tops, 90); struct Front { double top, level; }; std::map<int, Front> front; size_t j = 0;
    for (auto& k : lump) { const double t = tops[j++]; front[k.first] = {t, 17 + 8 * (0.6 * Step(p5, p90, t) + 0.4 * Step(120, 1300, (double)k.second.size()))}; }      // small stones stay behind, big lumps come forward
    Image b(clean.w, clean.h);
    for (int y = 0; y < b.h; ++y) for (int x = 0; x < b.w; ++x) {
        const Front& f = front[l[(size_t)(y + b.h) * w + x + b.w]]; const double d = dist.at(x, y);
        // Walls: steep, never vertical, with a rounded shoulder.
        b.at(x, y) = std::max(f.level + 0.95 * Clip(clean.at(x, y) - f.top, -15, 4), 5.0) * (0.70 * Step(0.2, 4.0, d) + 0.30 * Step(1.5, 12, d));
    }
    b = Blur(b, 0.55); const double lo = *std::min_element(b.v.begin(), b.v.end()), hi = Percentile(b.v, 99.8);
    return Map(b, [&](double x) { return Clip((x - lo) / (hi - lo), 0, 1); });
}
}  // namespace

bool Recipe::Read(const std::string& text) {
    std::istringstream s(text); std::string part; if (!std::getline(s, kind, ',')) return false;
    while (std::getline(s, part, ',')) {
        const size_t e = part.find('='); if (e == std::string::npos) return false;
        const std::string k = part.substr(0, e); const double v = atof(part.c_str() + e + 1);
        if (k == "pull") pull = v; else if (k == "reach") reach = v; else if (k == "grain") grain = v; else if (k == "boost") boost = v; else if (k == "sink") sink = v;
        else if (k == "steep") steep = v; else if (k == "wall") wall = v; else if (k == "joint") joint = v; else if (k == "seed") seed = (int)v; else return false;
    }
    for (const char* k : {"none", "surface", "coal", "bricks", "slabs", "logs", "bark", "straw"}) if (kind == k) return true;
    return false;
}

std::vector<uint8_t> Sculpt(const Recipe& r, double px, const TilePixels& t, const std::atomic<bool>& stop) {
    const size_t n = (size_t)t.size * t.size;
    if (r.kind == "none" || t.size < 16 || t.size > 2048 || t.size % 4 || t.normal.size() != n || (r.NeedsSpecular() && t.specular.size() != n * 4) || (r.NeedsColor() && t.color.size() != n * 4)) return {};
    t_stop = &stop;
    try {
        const Slopes s = Read(t.normal, t.size); Image h, spec; if (r.NeedsSpecular()) spec = Channel(t.specular, t.size, 0);
        if (r.kind == "surface") h = Surface(s, px, r); else if (r.kind == "coal") h = Coal(s, spec); else if (r.kind == "bricks") h = Bricks(s, spec, px); else if (r.kind == "slabs") h = Slabs(s, px, r);
        else if (r.kind == "logs") h = Logs(t.color, t.size); else if (r.kind == "bark") h = Bark(s, spec, px); else h = Straw(s, spec, px);
        if (r.kind != "coal") h = Softened(std::move(h), (r.steep > 0 ? r.steep : r.kind == "surface" ? 1.5 : 2.0) / (std::max(r.depth, 0.005) * px));
        std::vector<uint8_t> out(n); for (size_t i = 0; i < n; ++i) out[i] = (uint8_t)(Clip(h.v[i], 0, 1) * 255 + 0.5);
        return out;
    } catch (const Stopped&) { return {}; }
}
