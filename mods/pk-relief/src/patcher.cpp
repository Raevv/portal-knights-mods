#include "patcher.h"

#include <algorithm>
#include <cstring>

namespace patcher {
namespace {
using Tokens = std::vector<uint32_t>;

enum Op : uint32_t {
    OP_ENDIF = 21, OP_IF = 31, OP_CUSTOMDATA = 53, OP_MOV = 54, OP_MOVC = 55, OP_RET = 62, OP_RETC = 63, OP_SAMPLE = 69, OP_SAMPLE_D = 73, OP_SAMPLE_B = 74,
    OP_DCL_RESOURCE = 88, OP_DCL_CB = 89, OP_DCL_SAMPLER = 90, OP_DCL_INPUT = 95, OP_DCL_INPUT_PS_SIV = 100, OP_DCL_OUTPUT = 101, OP_DCL_OUTPUT_SIV = 103,
    OP_DCL_TEMPS = 104, OP_DCL_INDEXABLE = 105, OP_DCL_FLAGS = 106,
};
enum Kind : uint32_t { TEMP = 0, INPUT = 1, OUTPUT = 2, INDEXABLE = 3, IMM32 = 4, IMM64 = 5, SAMPLER = 6, RESOURCE = 7, CBUFFER = 8 };

uint32_t OpOf(uint32_t t) { return t & 0x7FF; }
bool IsDcl(uint32_t op) { return op >= OP_DCL_RESOURCE && op <= OP_DCL_FLAGS; }
uint32_t KindOf(uint32_t t) { return (t >> 12) & 0xFF; }

struct Ins { uint32_t op; size_t at, len; };

struct Code {
    Tokens t;                 // version, length, instructions
    std::vector<Ins> ins;
};

uint32_t U32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }

struct Chunk { uint32_t name; const uint8_t* data; uint32_t size; };
bool Chunks(const Bytes& b, std::vector<Chunk>& out) {
    if (b.size() < 32 || memcmp(b.data(), "DXBC", 4) || U32(&b[24]) != b.size()) return false;
    const uint32_t n = U32(&b[28]);
    if (n > 32 || 32 + n * 4ull > b.size()) return false;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t at = U32(&b[32 + i * 4]);
        if (at + 8ull > b.size()) return false;
        const uint32_t size = U32(&b[at + 4]);
        if (at + 8ull + size > b.size()) return false;
        out.push_back({U32(&b[at]), &b[at + 8], size});
    }
    return true;
}
constexpr uint32_t Name(const char (&s)[5]) { return (uint32_t)s[0] | (uint32_t)s[1] << 8 | (uint32_t)s[2] << 16 | (uint32_t)s[3] << 24; }

bool Read(const Bytes& b, Code& c, std::string& error) {
    std::vector<Chunk> chunks;
    if (!Chunks(b, chunks)) { error = "not a compiled shader"; return false; }
    for (const Chunk& k : chunks)
        if (k.name == Name("SHDR")) { c.t.resize(k.size / 4); memcpy(c.t.data(), k.data, c.t.size() * 4); }
    if (c.t.size() < 3 || c.t[0] != 0x00000040 || c.t[1] != c.t.size()) { error = "not a ps_4_0 shader"; return false; }   // pixel shader, 4.0
    for (size_t i = 2; i < c.t.size();) {
        const uint32_t op = OpOf(c.t[i]);
        const size_t len = op == OP_CUSTOMDATA ? (i + 1 < c.t.size() ? c.t[i + 1] : 0) : (c.t[i] >> 24) & 0x7F;
        if (!len || i + len > c.t.size()) { error = "unreadable instruction"; return false; }
        c.ins.push_back({op, i, len});
        i += len;
    }
    return true;
}

// Calls f(position of the operand, position of its first register number or 0) for each operand from "at" to "end", nested ones included.
template <class F> bool Operand(const Tokens& t, size_t& at, size_t end, F&& f) {
    if (at >= end) return false;
    const size_t head = at; const uint32_t o = t[at++];
    if (o >> 31) { if (at >= end) return false; if (t[at++] >> 31) return false; }     // one modifier (minus, absolute value)
    const uint32_t kind = KindOf(o);
    if (kind == IMM32) { at += (o & 3) == 2 ? 4 : 1; f(head, (size_t)0); return at <= end; }
    if (kind == IMM64) return false;
    const uint32_t dims = (o >> 20) & 3;
    size_t first = 0; std::vector<size_t> nested;
    for (uint32_t d = 0; d < dims; ++d) {
        const uint32_t form = (o >> (22 + 3 * d)) & 7;
        if (form == 0 || form == 3) { if (at >= end) return false; if (d == 0) first = at; ++at; }
        if (form == 2 || form == 3) { if (!Operand(t, at, end, f)) return false; }
        if (form == 1 || form == 4) return false;
    }
    f(head, first);
    return at <= end;
}
template <class F> bool Operands(const Tokens& t, const Ins& n, F&& f) {
    size_t at = n.at + 1; const size_t end = n.at + n.len;
    for (uint32_t h = t[n.at]; h >> 31; ++at) { if (at >= end) return false; h = t[at]; }   // extended opcodes
    while (at < end) if (!Operand(t, at, end, f)) return false;
    return at == end;
}

// ---- Writing ----
constexpr uint32_t REG = 2u | 1u << 20;                                     // 4 components, one register number
constexpr uint32_t Mask(uint32_t kind, uint32_t m) { return REG | m << 4 | kind << 12; }
constexpr uint32_t Swiz(uint32_t kind, uint32_t x, uint32_t y, uint32_t z, uint32_t w) { return REG | 1u << 2 | (x | y << 2 | z << 4 | w << 6) << 4 | kind << 12; }
constexpr uint32_t One(uint32_t kind, uint32_t c) { return REG | 2u << 2 | c << 4 | kind << 12; }
constexpr uint32_t Head(uint32_t op, uint32_t len) { return op | len << 24; }
constexpr uint32_t IF_NZ = OP_IF | 1u << 18;

uint32_t Rotl(uint32_t v, int s) { return v << s | v >> (32 - s); }
void Md5Block(uint32_t h[4], const uint8_t* p) {
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const int S[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    uint32_t m[16]; memcpy(m, p, 64);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; ++i) {
        uint32_t f; int g;
        if (i < 16) { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
        else { f = c ^ (b | ~d); g = (7 * i) & 15; }
        const uint32_t n = d; d = c; c = b;
        b += Rotl(a + f + K[i] + m[g], S[(i / 16) * 4 + (i & 3)]);
        a = n;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}
}  // namespace

// MD5, except for the way the last block is filled.
void Checksum(const uint8_t* data, size_t size, uint32_t out[4]) {
    const uint8_t* p = data + 20; const size_t n = size - 20;
    uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    const size_t whole = n & ~(size_t)63, rest = n - whole;
    for (size_t i = 0; i < whole; i += 64) Md5Block(h, p + i);
    const uint32_t bits = (uint32_t)n * 8, last = (bits >> 2) | 1;
    uint8_t b[64] = {};
    if (rest >= 56) {
        memcpy(b, p + whole, rest); b[rest] = 0x80; Md5Block(h, b);
        memset(b, 0, 64); memcpy(b, &bits, 4);
    } else {
        memcpy(b, &bits, 4); memcpy(b + 4, p + whole, rest); b[4 + rest] = 0x80;
    }
    memcpy(b + 60, &last, 4); Md5Block(h, b);
    memcpy(out, h, 16);
}

uint64_t Id(const void* code, size_t size) {
    uint64_t v = 0;
    if (code && size >= 32 && !memcmp(code, "DXBC", 4)) memcpy(&v, (const uint8_t*)code + 4, 8);
    return v;
}

bool Insert(const Bytes& game, const Bytes& ours, Bytes& out, std::string& error) {
    Code g, o;
    if (!Read(game, g, error)) { error = "game shader: " + error; return false; }
    if (!Read(ours, o, error)) { error = "our shader: " + error; return false; }
    auto fail = [&](const char* why) { error = why; return false; };

    // ---- Registers ----
    uint32_t gameTemps = 0, ourTemps = 0;
    for (const Ins& i : g.ins) if (i.op == OP_DCL_TEMPS) gameTemps = g.t[i.at + 1];
    for (const Ins& i : o.ins) if (i.op == OP_DCL_TEMPS) ourTemps = o.t[i.at + 1];
    const uint32_t base = gameTemps, result = base + ourTemps;              // our outputs become result + 0, 1, 2
    const uint32_t place = result, slope = result + 1, debug = result + 2, color = result + 3, total = result + 4;
    if (total > 4096) return fail("too many registers");

    // ---- Declarations ----
    Tokens t = {g.t[0], 0};
    std::vector<const Ins*> added;
    for (const Ins& i : o.ins) {
        if (!IsDcl(i.op)) { if (i.op == OP_CUSTOMDATA) return fail("our shader uses an array of constants: not supported"); continue; }
        if (i.op == OP_DCL_INDEXABLE) return fail("our shader uses an array of variables: not supported");
        if (i.op == OP_DCL_RESOURCE || i.op == OP_DCL_SAMPLER || i.op == OP_DCL_CB) added.push_back(&i);
        if (i.op >= OP_DCL_INPUT && i.op <= OP_DCL_INPUT_PS_SIV) {
            const uint32_t reg = o.t[i.at + 2]; bool there = false;
            for (const Ins& j : g.ins)
                if (j.op >= OP_DCL_INPUT && j.op <= OP_DCL_INPUT_PS_SIV && g.t[j.at + 2] == reg) there = ((g.t[j.at + 1] >> 4) & 15) == 15;
            if (!there) return fail("our shader needs a value that this game shader does not receive");
        }
    }
    uint32_t outputs = 0;
    for (const Ins& i : o.ins) if (i.op == OP_DCL_OUTPUT && ((o.t[i.at + 1] >> 4) & 15) == 15 && o.t[i.at + 2] < 32) outputs |= 1u << o.t[i.at + 2];
    if (outputs != 7) return fail("our shader must give exactly three results: place, slope and debug");
    size_t body = 0;
    while (body < g.ins.size() && (IsDcl(g.ins[body].op) || g.ins[body].op == OP_CUSTOMDATA)) {
        const Ins& i = g.ins[body++];
        const size_t at = t.size();
        t.insert(t.end(), g.t.begin() + i.at, g.t.begin() + i.at + i.len);
        if (i.op == OP_DCL_TEMPS) t[at + 1] = total;
        if (i.op == OP_DCL_CB || i.op == OP_DCL_RESOURCE || i.op == OP_DCL_SAMPLER)
            for (auto it = added.begin(); it != added.end();) {
                if ((*it)->op != i.op || o.t[(*it)->at + 2] != g.t[i.at + 2]) { ++it; continue; }
                if (i.op != OP_DCL_CB) return fail("our texture or sampler uses a place of the game");
                t[at + 3] = std::max(t[at + 3], o.t[(*it)->at + 3]);         // same constants: the larger size
                it = added.erase(it);
            }
    }
    if (!gameTemps) return fail("no variables in the game shader");
    for (const Ins* i : added) t.insert(t.end(), o.t.begin() + i->at, o.t.begin() + i->at + i->len);

    // ---- Our code ----
    bool ended = false, fine = true;
    for (const Ins& i : o.ins) {
        if (IsDcl(i.op)) continue;
        if (ended) return fail("our shader has a \"return\" before its end");
        if (i.op == OP_RET) { ended = true; continue; }
        if (i.op == OP_RETC) return fail("our shader has a \"return\" before its end");
        const size_t at = t.size();
        t.insert(t.end(), o.t.begin() + i.at, o.t.begin() + i.at + i.len);
        fine &= Operands(o.t, i, [&](size_t head, size_t reg) {
            const uint32_t kind = KindOf(o.t[head]);
            if (kind == TEMP) t[at + reg - i.at] += base;
            if (kind == OUTPUT) {
                if (o.t[reg] > 2) fine = false;
                t[at + head - i.at] &= ~(0xFFu << 12); t[at + reg - i.at] += result;    // TEMP is 0
            }
        });
        if (!fine) return fail("unknown instruction in our shader");
    }
    if (!ended) return fail("our shader has no end");

    // ---- The game's code ----
    int reads = 0, colors = 0; ended = false;
    for (; body < g.ins.size(); ++body) {
        const Ins& i = g.ins[body];
        if (ended || IsDcl(i.op) || i.op == OP_RETC) return fail("unexpected instruction order in the game shader");
        if (i.op == OP_RET) {
            ended = true;
            t.insert(t.end(), {Head(OP_MOVC, 9), Mask(TEMP, 7), color, Swiz(TEMP, 3, 3, 3, 3), debug, Swiz(TEMP, 0, 1, 2, 0), debug, Swiz(TEMP, 0, 1, 2, 0), color,
                               Head(OP_MOV, 5), Mask(OUTPUT, 15), 0, Swiz(TEMP, 0, 1, 2, 3), color, Head(OP_RET, 1)});
            continue;
        }
        const size_t at = t.size();
        t.insert(t.end(), g.t.begin() + i.at, g.t.begin() + i.at + i.len);
        std::vector<std::pair<size_t, size_t>> ops;
        if (i.op != OP_CUSTOMDATA && !Operands(g.t, i, [&](size_t head, size_t reg) { ops.push_back({head, reg}); })) return fail("unknown instruction in the game shader");
        for (auto& p : ops)
            if (KindOf(g.t[p.first]) == OUTPUT) {
                if (g.t[p.second] != 0) return fail("the game shader writes several pictures");
                t[at + p.first - i.at] &= ~(0xFFu << 12); t[at + p.second - i.at] = color; ++colors;
            }
        // sample dest, v2.xyxx, tN.xyzw, sN
        bool usesBase = false;
        for (auto& p : ops) if (KindOf(g.t[p.first]) == INPUT && g.t[p.second] == 2) usesBase |= g.t[p.first] == Swiz(INPUT, 0, 1, 0, 0);
        if (!usesBase) continue;
        if (i.op != OP_SAMPLE || g.t[i.at] >> 31 || i.len != 9 || ops.size() != 4 || KindOf(g.t[ops[0].first]) != TEMP) return fail("the game shader reads its textures in another way");
        const uint32_t* s = &g.t[i.at];
        t.insert(t.end(), {IF_NZ | 3u << 24, One(TEMP, 2), place,
                           Head(OP_SAMPLE_D, 13), s[1], s[2], Swiz(TEMP, 0, 1, 0, 0), place, s[5], s[6], s[7], s[8], Swiz(TEMP, 0, 1, 0, 0), slope, Swiz(TEMP, 2, 3, 2, 2), slope,
                           Head(OP_ENDIF, 1)});
        ++reads;
    }
    if (!ended || reads < 2 || !colors) return fail("the game shader does not have the expected reads");
    t[1] = (uint32_t)t.size();

    // ---- Container ----
    std::vector<Chunk> chunks; Chunks(game, chunks);
    std::vector<Chunk> kept;
    for (const Chunk& c : chunks) {
        if (c.name == Name("SHDR")) kept.push_back({c.name, (const uint8_t*)t.data(), (uint32_t)(t.size() * 4)});
        else if (c.name == Name("ISGN") || c.name == Name("OSGN")) kept.push_back(c);
    }
    if (kept.size() != 3) return fail("unexpected parts in the game shader");
    out.assign(32 + kept.size() * 4, 0);
    auto put = [&](size_t at, uint32_t v) { memcpy(&out[at], &v, 4); };
    for (size_t i = 0; i < kept.size(); ++i) {
        const size_t at = out.size(); out.resize(at + 8 + kept[i].size);
        put(32 + i * 4, (uint32_t)at); put(at, kept[i].name); put(at + 4, kept[i].size);
        memcpy(&out[at + 8], kept[i].data, kept[i].size);
    }
    memcpy(&out[0], "DXBC", 4); put(20, 1); put(24, (uint32_t)out.size()); put(28, (uint32_t)kept.size());
    uint32_t h[4]; Checksum(out.data(), out.size(), h); memcpy(&out[4], h, 16);
    return true;
}
}  // namespace patcher
