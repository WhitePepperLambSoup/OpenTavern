// Programs for the surfaces of models and for particles, one for every kind that occurs often: what a surface does not have is not in its program,
// and what is left is worked out without branches. Kinds nobody prepared go to one that can do more, or to the one for everything in render.cpp.
#pragma once
#include "gl.h"
#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

unsigned glProgram(const char *v, const char *f, std::string &err);
double nowMs();

namespace paint {
enum { SEE = 1, ADD = 2, NORMAL = 8, SPEC = 16, GLOW = 32, MASK = 64, MASK2 = 128, GLOW2 = 256, CUT = 512, PLAIN = 1024, RARE = 2048, SPLIT = 4096, ONE = 8192, NONE = 1 << 20, DUST = 1 << 21 };   // see-through, added, ..., no light, rims and other seldom things, pictures that lie differently, one bone for each corner

// What the chip is told, in blocks of four numbers.
struct Frame { float vp[16], svp[16], eye[4], lamp[8][4], tone[4], soft[4]; };     // soft: how far the four looks into the shadow picture are apart
struct Unit { float at[4], turn[4], team[4], hue[4]; };
struct Stuff {                                                  // one surface; layers: colour, glow, transparency, second glow, second transparency
    float num[4], tu[5][4], mo[5][4], pick[5][4], amt[5][4], rim[5][4], how[3][4], sp[4], sq[4], lim[5][4], odd[5][4], hole[2][4];
};

#define PAINT_BLOCKS R"(
layout(std140) uniform Frame { mat4 vp, svp; vec4 eye, lamp[8], tone, soft; };
layout(std140) uniform Unit { vec4 at, turn, team, hue; };
layout(std140) uniform Stuff { vec4 num, tu[5], mo[5], pick[5], amt[5], rim[5], how[3], sp, sq, lim[5], odd[5], hole[2]; };
)"
#define PAINT_BONES R"(
layout(std140) uniform Bones { vec4 m[768]; };
layout(location=0) in vec3 p; layout(location=1) in vec4 n; layout(location=2) in vec2 t; layout(location=3) in uvec4 b; layout(location=4) in vec4 w; layout(location=5) in vec4 g; layout(location=6) in vec2 t2;
vec3 spin(vec3 k) { return vec3(k.x * turn.x - k.y * turn.y, k.x * turn.y + k.y * turn.x, k.z); }
vec4 r0, r1, r2;                                                 // the rows of all bones that pull, mixed
void bend() {
    uvec4 j = b * 3u;
#ifdef ONE
    r0 = m[j.x]; r1 = m[j.x + 1u]; r2 = m[j.x + 2u];
#else
    r0 = w.x * m[j.x] + w.y * m[j.y] + w.z * m[j.z] + w.w * m[j.w];
    r1 = w.x * m[j.x + 1u] + w.y * m[j.y + 1u] + w.z * m[j.z + 1u] + w.w * m[j.w + 1u];
    r2 = w.x * m[j.x + 2u] + w.y * m[j.y + 2u] + w.z * m[j.z + 2u] + w.w * m[j.w + 2u];
#endif
}
vec3 body() { vec4 q = vec4(p, 1.0); return spin(vec3(dot(r0, q), dot(r1, q), dot(r2, q)) * at.w) + at.xyz + vec3(0.0, 0.0, turn.z); }
vec3 way(vec3 d) { return spin(vec3(dot(r0.xyz, d), dot(r1.xyz, d), dot(r2.xyz, d))); }
)"
static const char *const VS = PAINT_BLOCKS PAINT_BONES R"(
invariant gl_Position;
out vec2 u0;
#ifdef SPLIT
out vec2 u1; out vec2 u2; out vec2 u3; out vec2 u4;
#endif
#ifdef TURN
out vec3 nn;
#endif
#ifdef NORMAL
out vec3 gg; out vec3 bb;
#endif
#ifdef LOOK
out vec3 wp;
#endif
#ifdef LIT
out vec3 sh;
#endif
vec2 lie(int i) {
#ifdef SPLIT
    vec2 q = mix(t, t2, mo[i].z) / 2048.0;
#else
    vec2 q = t / 2048.0;
#endif
    return vec2(dot(tu[i].xy, q), dot(tu[i].zw, q)) + mo[i].xy;
}
void main() {
    bend();
    vec4 o = vec4(body(), 1.0);
    u0 = lie(0);
#ifdef SPLIT
    u1 = lie(1); u2 = lie(2); u3 = lie(3); u4 = lie(4);
#endif
#ifdef TURN
    nn = way(n.xyz);
#endif
#ifdef NORMAL
    gg = way(g.xyz); bb = cross(nn, gg) * n.w;
#endif
#ifdef LOOK
    wp = o.xyz;
#endif
#ifdef LIT
    sh = (svp * o).xyz;
#endif
    gl_Position = vp * o;
})";
static const char *const FS = PAINT_BLOCKS R"(
in vec2 u0; out vec4 o;
#ifdef SPLIT
in vec2 u1; in vec2 u2; in vec2 u3; in vec2 u4;
#define AT1 u1
#define AT2 u2
#define AT3 u3
#define AT4 u4
#else
#define AT1 u0
#define AT2 u0
#define AT3 u0
#define AT4 u0
#endif
#ifdef TURN
in vec3 nn;
#endif
#ifdef NORMAL
in vec3 gg; in vec3 bb;
#endif
#ifdef LOOK
in vec3 wp;
#endif
#ifdef LIT
in vec3 sh;
#endif
uniform sampler2D tex, tn, ts, te, ta, tb, tf; uniform sampler2DShadow shade;
#ifdef RARE
vec4 get(sampler2D s, vec2 q, int i) { return texture(s, clamp(q, lim[i].xy, lim[i].zw)); }
float edge(int i, float f) { return mix(rim[i].y, rim[i].z, pow(max(1.0 - f, 0.0001), rim[i].x)); }
#define RIM(i) edge(i, f)
#else
#define get(s, q, i) texture(s, q)
#define RIM(i) 1.0
#endif
vec3 one(vec4 e, int i) { return mix(e.rgb, vec3(dot(e, pick[i])), mo[i].w); }
vec3 tint(vec3 q, int i, float k) { return min(max(q * amt[i].x + amt[i].y, 0.0), amt[i].z) * k * amt[i].w; }
float mask(vec4 e, int i, float k) { return clamp((dot(e, pick[i]) * amt[i].x + amt[i].y) * k, 0.0, 1.0); }
vec3 glow(vec3 r, vec4 e, int i, vec4 h, float big, float k) {
    vec3 q = tint(one(e, i), i, k);
#ifdef RARE
    float s = mix(1.0, e.a * odd[i].x + odd[i].y, odd[i].z);
    return r * (h.x * (1.0 - s * odd[i].z)) + q * ((h.z + team.rgb * h.w) * (big * s) + r * h.y);
#else
    return r * h.x + q * ((h.z + team.rgb * h.w) * big + r * h.y);
#endif
}
vec3 film(vec3 c) { c *= tone.x; return c * (1.0 + c / tone.y) / (1.0 + c); }
void main() {
#ifdef TURN
    vec3 n = normalize(nn);
#endif
#ifdef LOOK
    vec3 v = normalize(eye.xyz - wp);
#endif
#ifdef NORMAL
    vec2 k = get(tn, u0, 0).ag * 2.0 - 1.0; n = normalize(normalize(gg) * k.x + normalize(bb) * k.y + n * sqrt(max(0.02, 1.0 - dot(k, k))));
#endif
#ifdef RARE
    float f = abs(dot(n, v));
#endif
    vec4 c = get(tex, u0, 0);
#ifdef RARE
    c = c * odd[0].x + odd[0].y;
#endif
    float a = 1.0;
#ifdef MASK
    a = mask(get(ta, AT2, 2), 2, RIM(2));
#ifdef MASK2
    a *= mask(get(tb, AT4, 4), 4, RIM(4));
#endif
#elif defined(SEE) || defined(ADD)
    a = max(c.a, how[2].z);
#endif
#ifdef SEE
    if (a < 0.004) discard;
#endif
#ifdef ADD
    a = a < 0.004 ? 0.0 : a;
#endif
#ifdef CUT
    if (a * 255.0 < num.z) discard;
    a = 1.0;
#endif
    vec3 col = mix(team.rgb, c.rgb, max(c.a, how[2].y));
#if defined(PLAIN) || defined(ADD) || defined(RARE)
    col = mix(col, vec3(dot(c, pick[0])), mo[0].w);
#endif
    col = tint(col, 0, RIM(0)) * hue.rgb;
#if defined(PLAIN) || defined(ADD)
    col *= mix(vec3(1.0), team.rgb, how[2].x);
#endif
#ifdef ADD
#ifdef GLOW
    col = glow(col, get(te, AT1, 1), 1, how[0], 1.0, RIM(1));
#endif
#ifdef GLOW2
    col = glow(col, get(tf, AT3, 3), 3, how[1], 1.0, RIM(3));
#endif
    o = vec4(col * a * hue.a * num.w, 0.0);
#else
    vec3 r = col;
#ifdef LIT
    vec3 q = vec3(sh.xy, sh.z - 0.0012);
    float s = (texture(shade, q + soft.xxz) + texture(shade, q + soft.yxz) + texture(shade, q + soft.xyz) + texture(shade, q + soft.yyz)) * 0.25;
    r = col * (lamp[0].xyz + lamp[2].xyz * max(dot(n, -lamp[1].xyz), 0.0) * s + lamp[4].xyz * max(dot(n, -lamp[3].xyz), 0.0) + lamp[6].xyz * max(dot(n, -lamp[5].xyz), 0.0));
#ifdef SPEC
    vec4 x = get(ts, u0, 0);
    r += abs(mix(x.rgb, vec3(dot(x, sp)), sq.x) - sq.y) * lamp[7].xyz * (pow(max(dot(n, normalize(v - lamp[1].xyz)), 0.0), num.x) * num.y * tone.z * s);
#endif
#endif
#ifdef GLOW
    r = glow(r, get(te, AT1, 1), 1, how[0], tone.w, RIM(1));
#endif
#ifdef GLOW2
    r = glow(r, get(tf, AT3, 3), 3, how[1], tone.w, RIM(3));
#endif
    a *= hue.a * num.w;
    o = vec4(film(r) * a, a);
#endif
})";
// Shadows: where the surface is, and for those with holes whether it is there at all.
static const char *const VS_S = PAINT_BLOCKS PAINT_BONES R"(
uniform mat4 sun;
#ifdef CUT
out vec2 uv;
#endif
void main() {
#ifdef CUT
    uv = t / 2048.0 * hole[1].xy;
#endif
    bend();
    gl_Position = sun * vec4(body(), 1.0);
})";
static const char *const FS_S = PAINT_BLOCKS R"(
#ifdef CUT
in vec2 uv; uniform sampler2D ta;
void main() { if (dot(texture(ta, uv), hole[0]) < 0.5) discard; }
#else
void main() {}
#endif
)";
// Particles and pictures on the ground, as FS_P in render.cpp.
enum { D_SEE = 1, D_ADD = 2, D_CUT = 4, D_PLAIN = 8, D_MASK = 16, D_MASK2 = 32, D_GLOW = 64, D_RARE = 128 };
static const char *const VS_D = R"(
layout(location=0) in vec3 p; layout(location=1) in vec2 t; layout(location=2) in vec4 c; layout(location=3) in float low; uniform mat4 vp; uniform vec4 lay[4], rim[4]; uniform vec4 full;
out vec2 u0; out vec4 k; out float above;
#ifdef MASK
out vec2 u1;
#endif
#ifdef MASK2
out vec2 u2;
#endif
#ifdef GLOW
out vec2 u3;
#endif
#ifdef RARE
out vec2 u4;
#endif
void main() {
    int q = gl_VertexID % 6; vec2 uq = vec2(q == 1 || q == 3 || q == 4 ? 1.0 : 0.0, q == 2 || q == 4 || q == 5 ? 0.0 : 1.0);
    u0 = mix(t, uq, full.x) * lay[0].xy;
#ifdef MASK
    u1 = mix(t, uq, full.y) * lay[1].xy;
#endif
#ifdef MASK2
    u2 = mix(t, uq, full.z) * lay[2].xy;
#endif
#ifdef GLOW
    u3 = mix(t, uq, full.w) * lay[3].xy;
#endif
#ifdef RARE
    u4 = (int(rim[0].z) == 8 ? uq : t) * rim[0].xy;
#endif
    k = c; above = low + 1.0; gl_Position = vp * vec4(p, 1.0);
})";
static const char *const FS_D = R"(
in vec2 u0; in vec4 k; in float above; out vec4 o; uniform sampler2D tex, ta, tb, te, tn; uniform vec3 day; uniform vec4 tone, rim[4], pick[4], amt[4], lim[4]; uniform vec4 how; uniform vec2 way; uniform vec3 team; uniform float bumps;
#ifdef MASK
in vec2 u1;
#endif
#ifdef MASK2
in vec2 u2;
#endif
#ifdef GLOW
in vec2 u3;
#endif
#ifdef RARE
in vec2 u4;
vec4 get(sampler2D s, vec2 q, int i) { return texture(s, clamp(q, lim[i].xy, lim[i].zw)); }
float edge(int i, float f) { if (bumps == 0.0 || rim[i].x < 0.5) return 1.0; float q = pow(max(1.0 - f, 0.0001), rim[i].y); return mix(rim[i].z, rim[i].w, rim[i].x > 1.5 ? 1.0 - q : q); }
#define RIM(i) edge(i, f)
#else
#define get(s, q, i) texture(s, q)
#define RIM(i) 1.0
#endif
vec3 tint(vec4 e, int i, float one) { vec3 q = mix(e.rgb, vec3(dot(e, pick[i])), one); return min(q * amt[i].x + amt[i].y, amt[i].z); }
float mask(vec4 e, int i) { return clamp(dot(e, pick[i]) * amt[i].x + amt[i].y, 0.0, 1.0); }
vec3 film(vec3 c) { c *= tone.x; return c * (1.0 + c / tone.y) / (1.0 + c); }
void main() {
#ifdef RARE
    float f = 1.0;
    if (bumps != 0.0) { vec2 m = texture(tn, u4).ag * 2.0 - 1.0; f = sqrt(max(0.0, 1.0 - dot(m, m))); }
#endif
    vec4 c = get(tex, u0, 0);
#ifdef MASK
    float a = mask(get(ta, u1, 1), 1) * RIM(2);
#elif defined(SEE)
    float a = c.a;
#else
    float a = 1.0;
#endif
#ifdef MASK2
    a *= mask(get(tb, u2, 2), 2);
#endif
    vec3 r = tint(c, 0, amt[0].w) * mix(vec3(1.0), team, how.y) * k.rgb * how.x * RIM(1);
#ifdef CUT
    if (a < 0.35) discard;
    a = 1.0;
#endif
    a *= k.a * clamp(above, 0.0, 1.0);
#ifndef PLAIN
    r = film(r * day);
#endif
#ifdef GLOW
    vec3 q = tint(get(te, u3, 3), 3, amt[3].w) * mix(vec3(1.0), team, how.w) * how.z * RIM(3);
    r = r * way.x + q * (k.rgb * way.x + r * way.y);
#endif
#ifdef ADD
    o = vec4(r * a, 0.0);
#else
    o = vec4(r * a, a);
#endif
})";

enum { L_VP, L_DAY, L_TONE, L_LAY, L_FULL, L_PICK, L_AMT, L_LIM, L_RIM, L_HOW, L_WAY, L_TEAM, L_BUMPS, L_SUN, LOCS };
struct Program { unsigned id = 0; uint32_t key = 0; int phase = -1, loc[LOCS]; };
struct Shop {
    std::vector<Program> made;                                  // 0 is none
    std::map<uint32_t, int> known;                              // kind of surface -> program; -1: the one for everything
    double ms = 0;
    int failed = 0;
    std::string first;                                          // what the driver said about the first one that failed
    Shop() : made(1) {}
    static std::string words(uint32_t k, const char *const *n, int c) { std::string s = "#version 330 core\n"; for (int i = 0; i < c; i++) if (k >> i & 1 && n[i]) s += std::string("#define ") + n[i] + "\n"; return s; }
    int make(uint32_t key, const std::string &head, const char *v, const char *f) {
        double t = nowMs();
        std::string err;
        unsigned p = glProgram((head + v).c_str(), (head + f).c_str(), err);
        ms += nowMs() - t;
        if (!p) { if (!failed++) first = err; return -1; }
        Program q;
        q.id = p; q.key = key;
        pUseProgram(p);
        static const char *const block[4] = {"Bones", "Frame", "Unit", "Stuff"}, *const slot[2][7] = {{"tex", "tn", "ts", "te", "ta", "tb", "tf"}, {"tex", "ta", "tb", "te", "tn", "", ""}};
        for (int i = 0; i < 4; i++) { unsigned b = pGetUniformBlockIndex(p, block[i]); if (b != GL_INVALID_INDEX) pUniformBlockBinding(p, b, i); }
        for (int i = 0; i < 7; i++) pUniform1i(pGetUniformLocation(p, slot[key >> 21 & 1][i]), i);
        pUniform1i(pGetUniformLocation(p, "shade"), 10);
        static const char *const names[LOCS] = {"vp", "day", "tone", "lay", "full", "pick", "amt", "lim", "rim", "how", "way", "team", "bumps", "sun"};
        for (int i = 0; i < LOCS; i++) q.loc[i] = pGetUniformLocation(p, names[i]);
        made.push_back(std::move(q));
        return (int)made.size() - 1;
    }
    int unit(uint32_t key) {                                     // makes one of these programs
        static const char *const n[] = {"SEE", "ADD", nullptr, "NORMAL", "SPEC", "GLOW", "MASK", "MASK2", "GLOW2", "CUT", "PLAIN", "RARE", "SPLIT", "ONE"};
        std::string h = words(key, n, 14);
        const bool lit = !(key & (PLAIN | ADD));
        if (key & (SPEC | RARE)) h += "#define LOOK\n";
        if (lit) h += "#define LIT\n";
        if (lit || key & RARE) h += "#define TURN\n";
        return known[key] = make(key, h, VS, FS);
    }
    int dust(uint32_t key) {                                     // for particles
        static const char *const n[] = {"SEE", "ADD", "CUT", "PLAIN", "MASK", "MASK2", "GLOW", "RARE"};
        return known[key] = make(key, words(key, n, 8), VS_D, FS_D);
    }
    int cast(bool one, bool cut) {                               // for shadows
        std::string h = "#version 330 core\n";
        if (one) h += "#define ONE\n";
        if (cut) h += "#define CUT\n";
        return make(NONE, h, VS_S, FS_S);
    }
    static uint32_t plain(uint32_t k) {                          // kinds that differ in little become one
        if (k & GLOW2) k |= GLOW;
        if (k & MASK2) k |= MASK;
        if (k & ADD) k &= ~(PLAIN | SPEC | SEE);
        else k = k & PLAIN ? k & ~SPEC : k | SPEC;
        if (k & RARE) k = (k | SPLIT | (k & ADD ? 0 : (uint32_t)GLOW)) & ~ONE;
        else if (k & (PLAIN | ADD)) k &= ~NORMAL;
        return k;
    }
    static bool serves(uint32_t can, uint32_t k) {              // a program that can do more may stand in: what is missing has no effect there
        if ((can ^ k) & (DUST | NONE)) return false;
        if (can & DUST) return (can & (D_SEE | D_ADD | D_CUT | D_PLAIN | D_MASK | D_MASK2)) == (k & (D_SEE | D_ADD | D_CUT | D_PLAIN | D_MASK | D_MASK2)) && (k & (D_GLOW | D_RARE) & ~can) == 0;
        const uint32_t same = SEE | ADD | CUT | PLAIN | MASK | NORMAL, more = GLOW | GLOW2 | RARE | SPLIT;
        if (can & ONE && !(k & ONE)) return false;
        return (can & same) == (k & same) && (k & more & ~can) == 0 && (!(k & MASK2) || can & MASK2) && (!(can & MASK2) || k & MASK2);
    }
    static int dear(uint32_t k) { if (k & DUST) return (k & D_GLOW ? 10 : 0) + (k & D_RARE ? 40 : 0); int c = 40; for (auto q : {std::make_pair(NORMAL, 25), std::make_pair(SPEC, 25), std::make_pair(GLOW, 20), std::make_pair(GLOW2, 20), std::make_pair(MASK, 10), std::make_pair(MASK2, 10), std::make_pair(RARE, 60), std::make_pair(SPLIT, 6)}) if (k & q.first) c += q.second; return k & ONE ? c : c + 8; }
    int find(uint32_t key) {                                    // the cheapest one there is
        auto i = known.find(key);
        if (i != known.end()) return i->second;
        int best = -1;
        for (size_t p = 1; p < made.size(); p++) if (!(made[p].key & NONE) && serves(made[p].key, key) && (best < 0 || dear(made[p].key) < dear(made[best].key))) best = (int)p;
        return known[key] = best;
    }
};
}
