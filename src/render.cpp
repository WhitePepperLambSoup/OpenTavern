// World renderer: terrain, decorations, animated units, missiles.
#include "render.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#define X(T, n) T p##n;
GLF(X)
#undef X
#ifdef __SWITCH__
#define X(T, n) T q##n;
GLBASE(X)
#undef X
#endif
bool glStart(GetProc gp, std::string &err) {
#ifdef __SWITCH__
#define X(T, n) if (!(q##n = (T)gp("gl" #n))) { err = "graphics driver lacks gl" #n; return false; }
    GLBASE(X)
#undef X
#endif
#define X(T, n) if (!(p##n = (T)gp("gl" #n))) { err = "graphics driver lacks gl" #n; return false; }
    GLF(X)
#undef X
    return true;
}

// ---------------------------------------------------------------- pack
bool Pak::open(const std::string &path) {
    if (!(fp = fopen(path.c_str(), "rb"))) return false;
    setvbuf(fp, nullptr, _IONBF, 0);                            // entries are read whole: the small buffer in between only costs (1 KB a call on the Switch)
    uint8_t h[12];
    if (fread(h, 1, 12, fp) != 12 || memcmp(h, "PAK1", 4)) return false;
    uint32_t n, hs;
    memcpy(&n, h + 4, 4); memcpy(&hs, h + 8, 4);
    std::vector<uint8_t> t(hs);
    if (fread(t.data(), 1, hs, fp) != hs) return false;
    size_t p = 0;
    for (uint32_t i = 0; i < n && p + 2 <= hs; i++) {
        uint16_t l; uint32_t at, sz;
        memcpy(&l, &t[p], 2);
        if (p + 10 + l > hs) return false;
        std::string k((const char *)&t[p + 2], l);
        memcpy(&at, &t[p + 2 + l], 4); memcpy(&sz, &t[p + 6 + l], 4);
        p += 10 + l;
        f[k] = {12ull + hs + at, sz};
    }
    return true;
}
std::vector<uint8_t> Pak::get(const std::string &n) const {
    auto i = f.find(n);
    if (i == f.end()) return {};
    std::vector<uint8_t> d(i->second.second);
    fseek(fp, (long)i->second.first, SEEK_SET);
    if (fread(d.data(), 1, d.size(), fp) != d.size()) return {};
    got += d.size();
    return d;
}
// ---------------------------------------------------------------- small matrix helpers (column major)
static void mul(const float *a, const float *b, float *o) {
    float r[16];
    for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++) { r[c * 4 + i] = 0; for (int k = 0; k < 4; k++) r[c * 4 + i] += a[k * 4 + i] * b[c * 4 + k]; }
    memcpy(o, r, sizeof r);
}
static bool invert(const float *m, float *o) {
    double a[4][8];
    for (int i = 0; i < 4; i++) for (int j = 0; j < 8; j++) a[i][j] = j < 4 ? m[j * 4 + i] : i == j - 4;
    for (int c = 0; c < 4; c++) {
        int b = c;
        for (int i = c; i < 4; i++) if (fabs(a[i][c]) > fabs(a[b][c])) b = i;
        if (fabs(a[b][c]) < 1e-12) return false;
        std::swap(a[b], a[c]);
        double k = a[c][c];
        for (int j = 0; j < 8; j++) a[c][j] /= k;
        for (int i = 0; i < 4; i++) if (i != c) { double q = a[i][c]; for (int j = 0; j < 8; j++) a[i][j] -= q * a[c][j]; }
    }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) o[j * 4 + i] = (float)a[i][j + 4];
    return true;
}

// ---------------------------------------------------------------- shaders
// Light as the original describes it: an ambient colour, three lamps, exposure and a white point. Only the key lamp casts shadows.
#define LIT R"(
uniform vec3 lamp[8]; uniform vec4 tone; uniform sampler2DShadow shade; uniform int shadows;   // ambient; key, fill, back as direction and colour; key highlight
float sun(vec4 q) {
    if (shadows == 0) return 1.0;
    vec3 c = q.xyz; vec2 e = vec2(0.75 / 2048.0, 0.0);
    if (c.x < 0.0 || c.y < 0.0 || c.x > 1.0 || c.y > 1.0) return 1.0;
    c.z -= 0.0012;
    return (texture(shade, c + vec3(e.x, e.x, 0.0)) + texture(shade, c + vec3(-e.x, e.x, 0.0)) + texture(shade, c + vec3(e.x, -e.x, 0.0)) + texture(shade, c + vec3(-e.x, -e.x, 0.0))) * 0.25;
}
vec3 lit(vec3 n, float s) { return lamp[0] + lamp[2] * max(dot(n, -lamp[1]), 0.0) * s + lamp[4] * max(dot(n, -lamp[3]), 0.0) + lamp[6] * max(dot(n, -lamp[5]), 0.0); }
vec3 film(vec3 c) { c *= tone.x; return c * (1.0 + c / tone.y) / (1.0 + c); }
)"
static const char *VS_U = R"(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec4 n; layout(location=2) in vec2 t; layout(location=3) in uvec4 b; layout(location=4) in vec4 w; layout(location=5) in vec4 g; layout(location=6) in vec2 t2;
layout(std140) uniform Bones { vec4 m[768]; };
uniform mat4 vp, svp; uniform vec4 at; uniform vec4 turn; uniform vec4 num[2];      // position + scale; cos, sin, height, -
out vec2 uv; out vec2 uw; out vec3 nn; out vec3 gg; out vec3 bb; out vec3 wp; out vec4 sp;
vec3 spin(vec3 k) { return vec3(k.x * turn.x - k.y * turn.y, k.x * turn.y + k.y * turn.x, k.z); }
void main() {
    vec4 q = vec4(p, 1.0); vec3 s = vec3(0.0), k = vec3(0.0), h = vec3(0.0);
    for (int i = 0; i < 4; i++) {
        uint j = b[i] * 3u; vec4 x = m[j], y = m[j + 1u], z = m[j + 2u];
        s += w[i] * vec3(dot(x, q), dot(y, q), dot(z, q)); k += w[i] * vec3(dot(x.xyz, n.xyz), dot(y.xyz, n.xyz), dot(z.xyz, n.xyz)); h += w[i] * vec3(dot(x.xyz, g.xyz), dot(y.xyz, g.xyz), dot(z.xyz, g.xyz));
    }
    wp = spin(s * at.w) + at.xyz + vec3(0.0, 0.0, turn.z);
    nn = spin(k); gg = spin(h); bb = cross(nn, gg) * n.w;
    uv = t / 2048.0 * num[1].xy; uw = t2 / 2048.0 * num[1].xy; sp = svp * vec4(wp, 1.0); gl_Position = vp * vec4(wp, 1.0);
})";
static const char *FS_U = R"(#version 330 core
in vec2 uv; in vec2 uw; in vec3 nn; in vec3 gg; in vec3 bb; in vec3 wp; in vec4 sp; out vec4 o;
uniform sampler2D tex, tn, ts, te, ta, tb, tf; uniform vec4 team; uniform vec3 eye; uniform vec4 num[2]; uniform ivec3 kind;      // blend, bits, channels
uniform vec4 hue; uniform vec4 turns[5], move[5], lay[5], rim[5];      // layers: how the picture lies (2x2), offset + uv set + plus, channel + way + strength, light towards the rim
vec2 at(int i) {
    int k = int(move[i].z); vec2 q = (k & 1) != 0 ? uw : uv; q = vec2(dot(turns[i].xy, q), dot(turns[i].zw, q)) + move[i].xy;
    if ((k & 4) != 0) q.x = clamp(q.x, 0.004, 0.996);
    if ((k & 8) != 0) q.y = clamp(q.y, 0.004, 0.996);
    return q;
}
vec4 turned(vec4 e, int i) { return (int(move[i].z) & 2) != 0 ? 1.0 - e : e; }
vec3 one(vec4 e, float ch) { return ch < 1.5 ? e.rgb : ch < 2.5 ? e.aaa : ch < 3.5 ? e.rrr : ch < 4.5 ? e.ggg : e.bbb; }
float mask(vec4 m, float ch) { return ch < 0.5 ? m.r : ch < 2.5 ? m.a : ch < 3.5 ? m.r : ch < 4.5 ? m.g : m.b; }
float edge(int i, float f) { if (rim[i].x < 0.5) return 1.0; float k = pow(max(1.0 - f, 0.0001), rim[i].y); return mix(rim[i].z, rim[i].w, rim[i].x > 1.5 ? 1.0 - k : k); }
vec3 tint(vec3 q, int i, float f) { q = max(q * lay[i].z + move[i].w, 0.0); if ((int(move[i].z) & 16) != 0) q = min(q, 1.0); return q * edge(i, f) * lay[i].w; }      // strength and added colour first, then the limit, then the extra light
vec3 glow(vec3 r, int i, vec4 e, float f, float big) {
    vec3 q = tint(one(e, lay[i].x), i, f);
    return lay[i].y < 0.5 ? r * q : lay[i].y < 1.5 ? r * q * 2.0 : lay[i].y < 2.5 ? r + q * big : lay[i].y < 3.5 ? mix(r, q * big, e.a) : r + q * team.rgb * big;
}
)" LIT R"(
void main() {
    vec3 n = normalize(nn), v = normalize(eye - wp);
    if ((kind.y & 8) != 0) { vec2 k = texture(tn, at(0)).ag * 2.0 - 1.0; n = normalize(normalize(gg) * k.x + normalize(bb) * k.y + n * sqrt(max(0.02, 1.0 - dot(k, k)))); }
    float f = abs(dot(n, v));
    vec4 c = turned(texture(tex, at(0)), 0);
    float a = (kind.y & 64) == 0 ? ((kind.y & 2) != 0 || kind.x == 0 ? 1.0 : c.a) : 1.0;
    if ((kind.y & 64) != 0) a = clamp((mask(turned(texture(ta, at(2)), 2), lay[2].x) * lay[2].z + move[2].w) * edge(2, f), 0.0, 1.0);
    if ((kind.y & 128) != 0) a *= clamp((mask(turned(texture(tb, at(4)), 4), lay[4].x) * lay[4].z + move[4].w) * edge(4, f), 0.0, 1.0);
    if (kind.x > 0 && a < 0.004) discard;
    if ((kind.y & 512) != 0) { if (a * 255.0 < float(kind.z & 255)) discard; a = 1.0; }
    vec3 col = (kind.y & 2) != 0 ? mix(team.rgb, c.rgb, c.a) : one(c, lay[0].x);
    col = tint(col, 0, f) * hue.rgb;
    if ((kind.y & 4) != 0 && lay[0].y > 3.5) col *= team.rgb;
    if (kind.x > 1) {
        if (kind.x == 4) { o = vec4(mix(vec3(1.0), col, a * hue.a), 0.0); return; }
        if (kind.x == 5) { o = vec4(mix(vec3(0.5), col, a * hue.a), 0.0); return; }
        if ((kind.y & 32) != 0) col = glow(col, 1, turned(texture(te, at(1)), 1), f, 1.0);
        if ((kind.y & 256) != 0) col = glow(col, 3, turned(texture(tf, at(3)), 3), f, 1.0);
        o = vec4(col * a * hue.a * num[0].z * ((kind.y & 1) != 0 ? 1.0 : 0.8), 0.0); return;
    }
    vec3 r = col;
    if ((kind.y & 1) == 0) {
        float s = sun(sp);
        r = col * lit(n, s);
        if ((kind.y & 16) != 0) r += abs(one(texture(ts, at(0)), float(kind.z >> 8 & 15)) - ((kind.z >> 12) != 0 ? 1.0 : 0.0)) * lamp[7] * (pow(max(dot(n, normalize(v - lamp[1])), 0.0), max(4.0, num[0].x)) * num[0].y * tone.z * s);
    }
    if ((kind.y & 32) != 0) r = glow(r, 1, turned(texture(te, at(1)), 1), f, tone.w);
    if ((kind.y & 256) != 0) r = glow(r, 3, turned(texture(tf, at(3)), 3), f, tone.w);
    a *= hue.a * num[0].z;
    o = vec4(film(r) * a, a);
})";
// Particles and pictures on the ground: coloured corners, daylight where the material asks for it.
static const char *FS_P = R"(#version 330 core
in vec2 uv; in vec2 uq; in vec4 k; in float above; out vec4 o; uniform sampler2D tex, ta, tb, te, tn; uniform ivec3 kind; uniform vec3 day; uniform vec4 tone, lay[4], rim[4]; uniform vec2 bright; uniform vec3 team;      // blend, bits; layers: tiles, channel + 8 whole picture + 16 inverted + 32 times + 64 twice times, strength
vec2 at(int i) { int h = int(lay[i].z); vec2 q = ((h & 8) != 0 ? uq : uv) * lay[i].xy; if ((h & 128) != 0) q.x = clamp(q.x, 0.004, 0.996); if ((h & 256) != 0) q.y = clamp(q.y, 0.004, 0.996); return q; }
vec4 turned(vec4 e, int i) { return (int(lay[i].z) & 16) != 0 ? 1.0 - e : e; }
vec3 one(vec4 e, int i) { int ch = int(lay[i].z) & 7; return ch < 2 ? e.rgb : ch == 2 ? e.aaa : ch == 3 ? e.rrr : ch == 4 ? e.ggg : e.bbb; }
vec3 tint(vec4 e, int i) { vec3 q = one(turned(e, i), i) * lay[i].w; int h = int(lay[i].z); if ((h & 512) != 0) q = min(q, 1.0); return (h & 1024) != 0 ? q * team : q; }
float mask(vec4 m, int i) { int ch = int(lay[i].z) & 7; return clamp((ch == 1 || ch == 2 ? m.a : ch == 4 ? m.g : ch == 5 ? m.b : m.r) * lay[i].w, 0.0, 1.0); }
vec3 film(vec3 c) { c *= tone.x; return c * (1.0 + c / tone.y) / (1.0 + c); }
float edge(int i, float f) { if ((kind.y & 32) == 0 || rim[i].x < 0.5) return 1.0; float q = pow(max(1.0 - f, 0.0001), rim[i].y); return mix(rim[i].z, rim[i].w, rim[i].x > 1.5 ? 1.0 - q : q); }
void main() {
    float f = 1.0;                                              // how far it is turned to the camera: the normal map tells, the particle itself faces it
    if ((kind.y & 32) != 0) { vec2 m = texture(tn, (int(rim[0].z) == 8 ? uq : uv) * rim[0].xy).ag * 2.0 - 1.0; f = sqrt(max(0.0, 1.0 - dot(m, m))); }
    vec4 c = texture(tex, at(0));
    float a = (kind.y & 2) != 0 ? 1.0 : kind.x == 1 ? c.a : 1.0;
    if ((kind.y & 2) != 0) a = mask(turned(texture(ta, at(1)), 1), 1) * edge(2, f);
    if ((kind.y & 8) != 0) a *= mask(turned(texture(tb, at(2)), 2), 2);
    vec3 r = tint(c, 0) * k.rgb * bright.x * edge(1, f);
    if (kind.x == 0) { if (a < 0.35) discard; a = 1.0; }
    a *= k.a * clamp(above, 0.0, 1.0);
    if ((kind.y & 1) == 0) r = film(r * day);
    if ((kind.y & 16) != 0) { vec3 q = tint(texture(te, at(3)), 3) * bright.y * edge(3, f); int way = int(lay[3].z) >> 5 & 3; r = way == 1 ? r * q : way == 2 ? r * q * 2.0 : r + q * k.rgb; }
    if (kind.x == 4) o = vec4(mix(vec3(1.0), r, a), 0.0);
    else if (kind.x == 5) o = vec4(mix(vec3(0.5), r, a), 0.0);
    else o = vec4(r * a, kind.x < 2 ? a : 0.0);
})";
static const char *FS_S = R"(#version 330 core
in vec2 uv; in vec3 nn; in vec3 gg; in vec3 bb; in vec3 wp; in vec4 sp; uniform sampler2D tex, ta; uniform ivec3 kind;
void main() { if (kind.x == 1 || (kind.y & 512) != 0) { float a = (kind.y & 64) != 0 ? (kind.z == 1 || kind.z == 2 ? texture(ta, uv).a : kind.z == 4 ? texture(ta, uv).g : kind.z == 5 ? texture(ta, uv).b : texture(ta, uv).r) : texture(tex, uv).a; if (a < 0.5) discard; } })";
// The ground: floors mixed by their weights, only those in use are read; bumps and gloss on top. The same corners serve the cliffs, whose wall is laid over the floor.
static const char *VS_T = R"(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec4 n; layout(location=2) in vec4 g; layout(location=3) in vec2 t; layout(location=4) in float z;
uniform mat4 vp, svp; uniform vec4 dim, lie; uniform vec3 eye, mist;      // lie: tiles and offset of the floors; mist: how thick, how fast it thins out upwards, where it starts
invariant gl_Position; out vec2 uv; out vec2 mv; out vec2 uc; out vec3 nn; out vec3 gg; out vec3 bb; out vec3 wp; out vec3 own; out vec4 sp; out float share; out float far_;
void main() {
    uv = vec2(p.x * lie.x + lie.z, 1.0 - p.y * lie.y - lie.w); mv = p.xy / dim.xy; uc = t / 2048.0; nn = n.xyz; gg = g.xyz; bb = cross(n.xyz, g.xyz) * g.w; wp = p; own = vec3(p.xy, z); share = n.w;
    float k = min(mist.y * (p.z - eye.z), -0.001); far_ = clamp(mist.x * distance(eye, p) * exp((mist.z - eye.z) * mist.y) * (1.0 - exp(-k)) / k, 0.0, 1.0);
    sp = svp * vec4(p, 1.0); gl_Position = vp * vec4(p, 1.0);
})";
static const char *FS_T = R"(#version 330 core
in vec2 uv; in vec2 mv; in vec3 nn; in vec3 wp; in vec4 sp; in float far_; out vec4 o;
uniform sampler2DArray g, b; uniform sampler2D ma, mb; uniform int floors[8]; uniform int fine; uniform vec2 gloss; uniform vec3 eye, haze;
)" LIT R"(
void main() {
    vec4 a = texture(ma, mv), c = texture(mb, mv), t = vec4(0.0);
    float w[8] = float[8](a.r, a.g, a.b, a.a, c.r, c.g, c.b, c.a);
    vec2 x = dFdx(uv), y = dFdy(uv), m = vec2(0.0);
    float lod = 0.5 * log2(max(dot(x, x), dot(y, y))) + log2(float(textureSize(g, 0).x));
    for (int i = 0; i < 8; i++) if (w[i] > 0.01 && floors[i] >= 0) {
        vec3 q = vec3(uv, float(floors[i]));
        t += textureLod(g, q, lod) * w[i];
        if (fine != 0) m += textureLod(b, q, lod).ag * w[i];
    }
    vec3 n = normalize(nn);
    float s = sun(sp);
    if (fine != 0) { m = m * 2.0 - 1.0; vec3 e = normalize(vec3(1.0, 0.0, 0.001) - n * n.x); n = normalize(e * m.x + cross(e, n) * m.y + n * sqrt(max(0.0, 1.0 - dot(m, m)))); }
    vec3 r = t.rgb * lit(n, s) * tone.z;
    if (fine != 0 && dot(n, lamp[1]) < 0.0) r += lamp[7] * (t.a * gloss.x * s * pow(max(dot(n, normalize(normalize(eye - wp) - lamp[1])), 0.0), max(1.0, gloss.y)));
    o = vec4(film(mix(r, haze, far_)), 1.0);
})";
// Walls of the cliffs: man-made ones by their own picture coordinates, natural ones laid on from three sides.
static const char *FS_C = R"(#version 330 core
in vec2 uc; in vec3 nn; in vec3 gg; in vec3 bb; in vec3 wp; in vec3 own; in vec4 sp; in float share; out vec4 o;
uniform sampler2D cd, cn, cs, ce; uniform vec4 num; uniform vec3 eye;      // shine, strength, glow, size when laid on from three sides
)" LIT R"(
void main() {
    vec3 n = normalize(nn), h, e = vec3(0.0); vec4 c;
    if (num.w <= 0.0) {
        c = texture(cd, uc); h = texture(cs, uc).rgb; e = texture(ce, uc).rgb;
        vec2 m = texture(cn, uc).ag * 2.0 - 1.0;
        n = normalize(normalize(gg) * m.x + normalize(bb) * m.y + n * sqrt(max(0.0, 1.0 - dot(m, m))));
    } else {
        vec3 w = clamp((abs(n) - 0.2) * 7.0, 0.0, 1.0), q = own * num.w, f = vec3(n.x < 0.0 ? -1.0 : 1.0, n.y < 0.0 ? -1.0 : 1.0, n.z < 0.0 ? -1.0 : 1.0), dx = dFdx(q), dy = dFdy(q), t = vec3(0.0);
        w = w * w * w; w /= w.x + w.y + w.z;
        float lod = 0.5 * log2(max(dot(dx, dx), dot(dy, dy))) + log2(float(textureSize(cd, 0).x));
        c = vec4(0.0); h = vec3(0.0);
        if (w.z > 0.01) { vec2 k = q.xy * vec2(f.z, -1.0), m = textureLod(cn, k, lod).ag * 2.0 - 1.0; c += textureLod(cd, k, lod) * w.z; h += textureLod(cs, k, lod).rgb * w.z; t += w.z * vec3(f.z * m.x, -m.y, 0.0); }
        if (w.y > 0.01) { vec2 k = q.xz * vec2(-f.y, -1.0), m = textureLod(cn, k, lod).ag * 2.0 - 1.0; c += textureLod(cd, k, lod) * w.y; h += textureLod(cs, k, lod).rgb * w.y; t += w.y * vec3(-f.y * m.x, 0.0, -m.y); }
        if (w.x > 0.01) { vec2 k = q.yz * vec2(f.x, -1.0), m = textureLod(cn, k, lod).ag * 2.0 - 1.0; c += textureLod(cd, k, lod) * w.x; h += textureLod(cs, k, lod).rgb * w.x; t += w.x * vec3(0.0, f.x * m.x, -m.y); }
        n = normalize(n + t);
    }
    float a = c.a * share, s = sun(sp);
    vec3 r = c.rgb * lit(n, s) + e * num.z * tone.w;
    if (dot(n, lamp[1]) < 0.0) r += h * lamp[7] * (num.y * tone.z * s * pow(max(dot(n, normalize(normalize(eye - wp) - lamp[1])), 0.0), max(1.0, num.x)));
    o = vec4(film(r) * a, a);
})";
static const char *VS_W = R"(#version 330 core
layout(location=0) in vec4 p; uniform mat4 vp, svp; uniform vec3 eye, mist; out vec3 wp; out vec4 sp; out float deep; out float far_;
void main() {
    wp = p.xyz; deep = p.w; sp = svp * vec4(p.xyz, 1.0); gl_Position = vp * vec4(p.xyz, 1.0);
    float k = min(mist.y * (p.z - eye.z), -0.001); far_ = clamp(mist.x * distance(eye, p.xyz) * exp((mist.z - eye.z) * mist.y) * (1.0 - exp(-k)) / k, 0.0, 1.0);
})";
static const char *FS_W = R"(#version 330 core
in vec3 wp; in vec4 sp; in float deep; in float far_; out vec4 o;
uniform sampler2DArray rip; uniform vec4 col, num; uniform vec2 rim; uniform vec3 eye, haze, sky; uniform float time;      // num: thickness, shine, its strength, waves; rim: least reflection, its power
)" LIT R"(
void main() {
    float f = floor(mod(time * 15.0, float(textureSize(rip, 0).z)));
    vec2 q = vec2(wp.x, -wp.y) * 0.125, k = texture(rip, vec3(q + time * vec2(0.03, 0.03), f)).xy + texture(rip, vec3(q - time * vec2(0.03, 0.03) + 0.37, f)).xy - 1.0;
    vec3 n = normalize(vec3(k.x * num.w, -k.y * num.w, 1.0)), e = normalize(eye - wp);
    float s = sun(sp), r = clamp(pow(1.0 - max(dot(e, n), 0.0), rim.y) + rim.x, 0.0, 1.0), t = clamp(num.x * deep, col.a, 1.0), a = 1.0 - (1.0 - t) * (1.0 - r);
    vec3 c = film(col.rgb * lit(n, s) * tone.z) * t * (1.0 - r) + film(sky) * r + film(lamp[7] * (num.z * s * pow(max(dot(n, normalize(e - lamp[1])), 0.0), num.y)));
    o = vec4(mix(c, film(haze) * a, far_), a);
})";
static const char *FS_L = R"(#version 330 core
in vec3 wp; in vec4 sp; out vec4 o;
uniform sampler2D la, lr, le, ln; uniform vec4 lay[3], way; uniform vec3 eye; uniform float time;      // strength, tiles, then for the crust: glow, how solid, shine, its strength
)" LIT R"(
void main() {
    vec2 q = vec2(wp.x, -wp.y) / 8.0, m = texture(ln, q).ag * 2.0 - 1.0;
    vec3 c = (texture(la, q * lay[0].y + fract(way.xy * time)).rgb * lay[0].x + texture(la, q * lay[1].y + fract(way.zw * time)).rgb * lay[1].x) * tone.w;
    vec3 n = normalize(vec3(m.x, -m.y, sqrt(max(0.0, 1.0 - dot(m, m)))));
    vec4 d = texture(lr, q);
    float s = sun(sp);
    vec3 r = d.rgb * lay[0].z * lit(n, s) + texture(le, q).rgb * lay[2].x * tone.w;
    if (dot(n, lamp[1]) < 0.0) r += d.rgb * lamp[7] * (lay[2].w * tone.z * s * pow(max(dot(n, normalize(normalize(eye - wp) - lamp[1])), 0.0), lay[2].z));
    o = vec4(film(mix(c, r, clamp(d.a * lay[2].y, 0.0, 1.0))), 1.0);
})";
static const char *VS_B = R"(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec2 t; layout(location=2) in vec4 c; layout(location=3) in float low; uniform mat4 vp; out vec2 uv; out vec2 uq; out vec4 k; out float above;
void main() { int q = gl_VertexID % 6; uq = vec2(q == 1 || q == 3 || q == 4 ? 1.0 : 0.0, q == 2 || q == 4 || q == 5 ? 0.0 : 1.0); uv = t; k = c; above = low + 1.0; gl_Position = vp * vec4(p, 1.0); })";
static const char *FS_B = R"(#version 330 core
in vec2 uv; in vec4 k; out vec4 o; void main() { if (k.a > 8.0) { float r = length(uv), e = fwidth(r) * 1.2; float s = smoothstep(0.86 - e, 0.86, r) * (1.0 - smoothstep(0.96, 0.96 + e, r)); o = vec4(k.rgb * s, s); return; } float d = max(0.0, 1.0 - length(uv)); o = vec4(k.rgb * d * d * k.a * 2.0, 0.0); if (k.a < 0.0) o = vec4(0.0, 0.0, 0.0, smoothstep(0.0, 0.8, d) * -k.a); })";

unsigned glProgram(const char *v, const char *f, std::string &err) {
    unsigned p = pCreateProgram();
    for (int i = 0; i < 2; i++) {
        unsigned s = pCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        const char *q = i ? f : v;
        pShaderSource(s, 1, &q, nullptr);
        pCompileShader(s);
        int ok = 0;
        pGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) { char b[1500] = ""; pGetShaderInfoLog(s, sizeof b, nullptr, b); err += std::string(i ? "fragment: " : "vertex: ") + b; return 0; }
        pAttachShader(p, s);
    }
    pLinkProgram(p);
    int ok = 0;
    pGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char b[1500] = ""; pGetProgramInfoLog(p, sizeof b, nullptr, b); err += std::string("link: ") + b; return 0; }
    return p;
}

// ---------------------------------------------------------------- loading
unsigned Render::texture(const std::string &n, int *ow, int *oh) {
    auto i = tex.find(n);
    if (i != tex.end()) { if (ow) *ow = i->second.w; if (oh) *oh = i->second.h; return i->second.id; }
    unsigned id = white;
    int fw = 0, fh = 0;
    auto d = pak->get(n);
    if (d.size() > 20) {
        uint32_t f, w, h, mips;
        memcpy(&f, &d[4], 4); memcpy(&w, &d[8], 4); memcpy(&h, &d[12], 4); memcpy(&mips, &d[16], 4);
        fw = (int)w; fh = (int)h;
        const uint8_t *p = d.data() + 20, *e = d.data() + d.size();
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        int lv = 0;
        if (!f) { glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p); pGenerateMipmap(GL_TEXTURE_2D); lv = 8; }
        else for (; lv < (int)mips; lv++) {
            if (lv && w < 8 && h < 8) break;                      // nobody sees the smallest ones, and each costs the Switch driver a buffer of its own
            int sz = std::max(1u, (w + 3) / 4) * std::max(1u, (h + 3) / 4) * (f == 1 ? 8 : 16);
            if (p + sz > e) break;
            pCompressedTexImage2D(GL_TEXTURE_2D, lv, f == 1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT : f == 2 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, w, h, 0, sz, p);
            p += sz; w = std::max(1u, w / 2); h = std::max(1u, h / 2);
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, std::max(0, lv - 1));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lv > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    tex[n] = {id, fw, fh};
    if (ow) *ow = fw;
    if (oh) *oh = fh;
    return id;
}
int Render::model(const std::string &n) {
    auto i = modelId.find(n);
    if (i != modelId.end()) return i->second;
    Model m;
    m.raw = pak->get(n);
    if (m.raw.size() < 36 || memcmp(m.raw.data(), "MDL8", 4)) return modelId[n] = -1;
    const uint8_t *p = m.raw.data() + 4;
    auto u32 = [&] { uint32_t v; memcpy(&v, p, 4); p += 4; return v; };
    memcpy(m.lo, p, 12); memcpy(m.hi, p + 12, 12); p += 24;
    uint32_t nv = u32(), ni = u32();
    pGenVertexArrays(1, &m.vao); pBindVertexArray(m.vao);
    pGenBuffers(1, &m.vb); pBindBuffer(GL_ARRAY_BUFFER, m.vb); pBufferData(GL_ARRAY_BUFFER, nv * 36, p, GL_STATIC_DRAW); p += nv * 36;
    pGenBuffers(1, &m.ib); pBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ib); pBufferData(GL_ELEMENT_ARRAY_BUFFER, ni * 2, p, GL_STATIC_DRAW); p += ni * 2 + (ni & 1) * 2;
    for (int a = 0; a < 7; a++) pEnableVertexAttribArray(a);
    pVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 36, (void *)0);
    pVertexAttribPointer(1, 4, GL_BYTE, GL_TRUE, 36, (void *)12);
    pVertexAttribPointer(2, 2, GL_SHORT, GL_FALSE, 36, (void *)16);
    pVertexAttribIPointer(3, 4, GL_UNSIGNED_BYTE, 36, (void *)20);
    pVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_TRUE, 36, (void *)24);
    pVertexAttribPointer(5, 4, GL_BYTE, GL_TRUE, 36, (void *)28);
    pVertexAttribPointer(6, 2, GL_SHORT, GL_FALSE, 36, (void *)32);
    for (uint32_t k = u32(); k--; ) {
        Part q;
        q.first = u32(); q.count = u32(); q.blend = u32(); q.bits = u32();
        memcpy(&q.share, p, 320); p += 320;
        for (int a = 0; a < 7; a++, p += 48) { q.t[a] = *p ? texture("t/" + std::string((const char *)p)) : white; if (a && *p) q.bits |= 4u << a; }
        m.parts.push_back(q);
    }
    for (uint32_t k = u32(); k--; ) { Bone b; memcpy(&b.parent, p, 4); memcpy(b.rest, p + 4, 40); memcpy(b.inv, p + 44, 48); p += 92; m.bones.push_back(b); }
    for (uint32_t k = u32(); k--; ) {
        Seq s;
        s.name = (const char *)p; p += 8;
        s.len = (float)u32();
        for (uint32_t t = u32(); t--; ) {
            uint16_t b, c;
            memcpy(&b, p, 2); memcpy(&c, p + 2, 2); p += 4;
            int n2 = (int)u32();
            s.tr.push_back({b, c, n2, (const float *)p, (const float *)(p + n2 * 4)});
            p += n2 * (c == 1 ? 20 : 16);
        }
        m.seq.push_back(std::move(s));
    }
    for (uint32_t k = u32(); k--; p += 32) { uint32_t b; memcpy(&b, p + 28, 4); m.place.emplace((const char *)p, (int)b); }
    auto keys = [&](int w) { Keys k; k.n = (int)u32(); k.t = (const float *)p; k.v = (const float *)(p + k.n * 4); p += k.n * 4 * (1 + w); return k; };
    auto skin = [&](Skin &s, bool cells = false) { s.blend = u32(); s.bits = u32(); memcpy(&s.bright, p, 72); p += 72; if (!cells) for (int i = 2; i < 16; i += 4) s.lay[i] = (float)((int)s.lay[i] & ~8); };
    auto pics = [&](Skin &s) { for (unsigned &t : s.t) { t = *p ? texture("t/" + std::string((const char *)p)) : white; p += 48; }
        if (s.bits & 32) { memcpy(s.rim, p, 64); p += 64; s.tn = *p ? texture("t/" + std::string((const char *)p)) : white; p += 48; if (s.tn == white) s.bits &= ~32u; } };
    for (uint32_t k = u32(); k--; ) {
        Dust d;
        d.bone = (int)u32(); d.flags = u32(); d.type = u32(); d.area = u32(); d.emit = u32(); d.most = u32();
        uint32_t g = u32(); d.cols = std::max(1u, g & 0xFFFF); d.rows = std::max(1u, g >> 16);
        d.frames = u32(); d.rand = u32();
        skin(d.skin, true);
        memcpy(d.col, p, 24); memcpy(d.n, p + 24, 180); p += 204;
        pics(d.skin);
        for (size_t s = 0; s < m.seq.size(); s++) { d.rate.push_back(keys(1)); d.burst.push_back(keys(1)); }
        m.dust.push_back(std::move(d));
    }
    for (uint32_t k = u32(); k--; ) { uint16_t a[2]; memcpy(a, p, 4); p += 4; Slide s; s.part = a[0]; s.which = a[1]; s.seq = (int)u32(); s.k = keys((a[1] >= 8 && a[1] < 16) || a[1] >= 40 ? 2 : 1); if (s.part < (int)m.parts.size()) { m.parts[s.part].moves = true; m.slides.push_back(s); } }
    for (uint32_t k = u32(); k--; ) { Splat s; memcpy(s.box, p, 16); p += 16; skin(s.skin); pics(s.skin); m.splats.push_back(s); }
    for (uint32_t k = u32(); k--; ) {
        Rib r;
        r.bone = (int)u32(); r.type = u32(); r.cull = u32(); r.flags = u32(); r.on = u32();
        skin(r.skin);
        memcpy(r.col, p, 12); memcpy(r.n, p + 12, 60); p += 72;
        pics(r.skin);
        for (size_t s = 0; s < m.seq.size(); s++) for (int w : {1, 1, 1, 3, 4, 4, 4}) r.k.push_back(keys(w));
        m.ribs.push_back(std::move(r));
    }
    auto end = m.place.find("beam end");
    if (end != m.place.end()) m.end = end->second;
    models.push_back(std::move(m));
    return modelId[n] = (int)models.size() - 1;
}
unsigned Render::stack(const std::string &n) {                    // several pictures of one size as the layers of one texture
    auto d = pak->get(n);
    unsigned id = 0;
    if (d.size() < 24 || memcmp(d.data(), "ARR1", 4)) return 0;
    uint32_t f, w, h, mips, many;
    memcpy(&f, &d[4], 4); memcpy(&w, &d[8], 4); memcpy(&h, &d[12], 4); memcpy(&mips, &d[16], 4); memcpy(&many, &d[20], 4);
    size_t one = many ? (d.size() - 24) / many : 0, at = 0;
    if (!f || !one) return 0;
    glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D_ARRAY, id);
    int lv = 0;
    for (std::vector<uint8_t> b; lv < (int)mips; lv++) {
        size_t sz = (size_t)std::max(1u, (w + 3) / 4) * std::max(1u, (h + 3) / 4) * (f == 1 ? 8 : 16);
        if (at + sz > one) break;
        b.clear();
        for (uint32_t k = 0; k < many; k++) b.insert(b.end(), d.begin() + 24 + k * one + at, d.begin() + 24 + k * one + at + sz);
        pCompressedTexImage3D(GL_TEXTURE_2D_ARRAY, lv, f == 1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT : f == 2 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, w, h, many, 0, (int)b.size(), b.data());
        at += sz; w = std::max(1u, w / 2); h = std::max(1u, h / 2);
    }
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, std::max(0, lv - 1));
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, lv > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return id;
}
bool Render::terrain(std::string &err) {
    auto d = pak->get("terrain");
    if (d.size() < 20 || memcmp(d.data(), "TER1", 4)) { err = "no terrain in the pack"; return false; }
    uint32_t q[4];
    memcpy(q, &d[4], 16);
    tw = q[0]; th = q[1];
    int mw = q[2], mh = q[3], bw = mw / 64, bh = mh / 64;
    const uint8_t *p = d.data() + 20;
    hm.resize(tw * th);
    for (int i = 0; i < tw * th; i++) { uint16_t v; memcpy(&v, p + i * 2, 2); hm[i] = v / 2000.f; }
    p += tw * th * 2;
    const uint8_t *blocks = p;
    p += bw * bh;
    const uint8_t *open = p + (size_t)mw * mh * 4;                  // cells the map leaves open, where a model reaches below the ground
    if (open + (tw - 1) * (th - 1) > d.data() + d.size()) open = nullptr;
    const uint8_t *flat = open ? open + (tw - 1) * (th - 1) : nullptr;          // the ground without its cliff steps: a floor next to a cliff is level
    if (flat && flat + tw * th * 2 > d.data() + d.size()) flat = nullptr;
    auto rise = [&](int x, int y) { uint16_t q2; if (!flat) return hm[y * tw + x]; memcpy(&q2, flat + (y * tw + x) * 2, 2); return q2 * 1.544724e-4f; };
    std::vector<float> v;
    for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++)
        for (float f : {(float)x, (float)y, hm[y * tw + x], (rise(std::max(0, x - 1), y) - rise(std::min(tw - 1, x + 1), y)) / 2, (rise(x, std::max(0, y - 1)) - rise(x, std::min(th - 1, y + 1))) / 2, 1.0f}) v.push_back(f);
    auto rock = pak->get("cliffs");                                   // cells that a cliff piece covers have no plain ground
    bool steps = rock.size() > 16 && !memcmp(rock.data(), "CLF1", 4);
    std::vector<uint32_t> ix;
    for (int set = 0; set < 8; set++) for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) if (blocks[by * bw + bx] == set) {
        Patch t{(int)ix.size(), 0, set, bx * 8.f, by * 8.f};
        for (int y = by * 8; y < by * 8 + 8 && y < th - 1; y++) for (int x = bx * 8; x < bx * 8 + 8 && x < tw - 1; x++) {
            if ((open && open[y * (tw - 1) + x]) || (steps && rock[16 + y * (tw - 1) + x])) continue;
            uint32_t a = y * tw + x;
            for (uint32_t k : {a, a + 1, a + tw, a + 1, a + tw + 1, a + (uint32_t)tw}) ix.push_back(k);
        }
        if ((t.count = (int)ix.size() - t.first)) patches.push_back(t);
    }
    unsigned vb, ib;
    pGenVertexArrays(1, &tVao); pBindVertexArray(tVao);
    pGenBuffers(1, &vb); pBindBuffer(GL_ARRAY_BUFFER, vb); pBufferData(GL_ARRAY_BUFFER, v.size() * 4, v.data(), GL_STATIC_DRAW);
    pGenBuffers(1, &ib); pBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib); pBufferData(GL_ELEMENT_ARRAY_BUFFER, ix.size() * 4, ix.data(), GL_STATIC_DRAW);
    pEnableVertexAttribArray(0); pVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (void *)0);
    pEnableVertexAttribArray(1); pVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void *)12);
    if (steps) {
        uint32_t c[3];
        memcpy(c, &rock[4], 12);
        size_t at = 16 + (((tw - 1) * (th - 1) + 3) & ~3), it = at + c[0] * 28ull, pt = it + c[1] * 4ull;
        if (pt + c[2] * 20ull > rock.size()) { err = "the cliffs in the pack are cut short"; return false; }
        pGenVertexArrays(1, &cVao); pBindVertexArray(cVao);
        pGenBuffers(1, &vb); pBindBuffer(GL_ARRAY_BUFFER, vb); pBufferData(GL_ARRAY_BUFFER, c[0] * 28, &rock[at], GL_STATIC_DRAW);
        pGenBuffers(1, &ib); pBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib); pBufferData(GL_ELEMENT_ARRAY_BUFFER, c[1] * 4, &rock[it], GL_STATIC_DRAW);
        for (int k = 0; k < 5; k++) pEnableVertexAttribArray(k);
        pVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 28, (void *)0); pVertexAttribPointer(1, 4, GL_BYTE, GL_TRUE, 28, (void *)12); pVertexAttribPointer(2, 4, GL_BYTE, GL_TRUE, 28, (void *)16);
        pVertexAttribPointer(3, 2, GL_SHORT, GL_FALSE, 28, (void *)20); pVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, 28, (void *)24);
        for (uint32_t k = 0; k < c[2]; k++) { uint32_t b[5]; memcpy(b, &rock[pt + k * 20], 20); cliffs.push_back({(int)b[3], (int)b[4], (int)b[2], b[0] * 8.f, b[1] * 8.f}); }
    }
    // floors, cliff materials, water and fog
    land.colour = stack("ground/colour"); land.bump = stack("ground/bump"); land.ripple = stack("ground/ripple");
    auto wet = pak->get("water");
    std::string s = pak->text("land.tsv");
    std::vector<float> sea;
    for (size_t i = 0; i < s.size(); ) {
        size_t e = s.find('\n', i);
        if (e == std::string::npos) e = s.size();
        std::vector<std::string> c(1);
        for (; i < e; i++) if (s[i] == '\t') c.emplace_back(); else if (s[i] != '\r') c.back() += s[i];
        i = e + 1;
        auto f = [&](size_t k) { return k < c.size() ? (float)atof(c[k].c_str()) : 0.f; };
        auto pic = [&](size_t k) { return k < c.size() && !c[k].empty() ? texture(c[k]) : black; };
        if (c[0] == "tiling") for (int k = 0; k < 4; k++) land.lie[k] = f(k + 1);
        if (c[0] == "fog") for (int k = 0; k < 3; k++) { land.haze[k] = f(k + 1); land.mist[k] = f(k + 4); }
        if (c[0] == "sky") for (int k = 0; k < 3; k++) land.sky[k] = f(k + 1);
        if (c[0] == "floors") for (int k = 0; k < 64; k++) land.floors[k] = (int)f(k + 1);
        if (c[0] == "cliff") land.rock.push_back({{pic(1), pic(2), pic(3), pic(4)}, {f(5), f(6), f(7), f(8)}});
        if (c[0] == "water") {
            Pool q{(int)sea.size() / 4, 0, f(2) > 0, {f(4), f(5), f(6), f(7)}, {f(8), f(9), f(10), f(13)}, {f(11), f(12)}};
            for (size_t k = (size_t)f(15); k < (size_t)f(15) + (size_t)f(16) && k * 4 + 4 <= wet.size(); k++) {
                uint16_t at[2];
                memcpy(at, &wet[k * 4], 4);
                for (int j : {0, 1, 2, 1, 3, 2}) { int x = at[0] + (j & 1), y = at[1] + (j >> 1); for (float w : {(float)x, (float)y, f(3), f(3) - hm[y * tw + x]}) sea.push_back(w); }
            }
            q.count = (int)sea.size() / 4 - q.first;
            if (q.count) land.pools.push_back(q);
        }
        if (c[0] == "lava") land.lava.push_back({{pic(1), pic(2), pic(3)}, {f(4), f(5), f(7), f(8), f(9), f(10), f(11), f(12)}});
    }
    if (!sea.empty()) {
        pGenVertexArrays(1, &wVao); pBindVertexArray(wVao);
        pGenBuffers(1, &vb); pBindBuffer(GL_ARRAY_BUFFER, vb); pBufferData(GL_ARRAY_BUFFER, sea.size() * 4, sea.data(), GL_STATIC_DRAW);
        pEnableVertexAttribArray(0); pVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, (void *)0);
    }
    size_t n = (size_t)mw * mh;
    std::vector<uint16_t> t(n);
    for (int k = 0; k < 2; k++) {                                // four layers of four bits in each picture
        for (size_t i = 0; i < n; i++) t[i] = (uint16_t)(p[(k * 2) * n + i] << 8 | p[(k * 2 + 1) * n + i]);
        glGenTextures(1, &mask[k]);
        glBindTexture(GL_TEXTURE_2D, mask[k]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA4, mw, mh, 0, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, t.data());
        for (unsigned a : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, a, GL_LINEAR);
        for (unsigned a : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, a, GL_CLAMP_TO_EDGE);
    }
    return true;
}
bool Render::init(Pak &pk, SceneMaker &maker, std::string &err, const std::function<void(float)> &progress) {
    crew.start();
    pak = &pk;
    if (!(progU = glProgram(VS_U, FS_U, err)) || !(progS = glProgram(VS_U, FS_S, err)) || !(progT = glProgram(VS_T, FS_T, err)) || !(progC = glProgram(VS_T, FS_C, err)) || !(progW = glProgram(VS_W, FS_W, err)) || !(progL = glProgram(VS_W, FS_L, err)) || !(progB = glProgram(VS_B, FS_B, err)) || !(progP = glProgram(VS_B, FS_P, err))) return false;
    pUniformBlockBinding(progU, pGetUniformBlockIndex(progU, "Bones"), 0);
    pUniformBlockBinding(progS, pGetUniformBlockIndex(progS, "Bones"), 0);
    glGenTextures(1, &shadowTex);
    glBindTexture(GL_TEXTURE_2D, shadowTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 2048, 2048, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    pGenFramebuffers(1, &shadowFbo);
    pBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
    pFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex, 0);
    glDrawBuffer(GL_NONE); glReadBuffer(GL_NONE);
    shadowOn = pCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    pBindFramebuffer(GL_FRAMEBUFFER, 0);
    glGenTextures(1, &white);
    glBindTexture(GL_TEXTURE_2D, white);
    uint32_t one = 0xFFFFFFFF;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &one);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glGenTextures(1, &black); glBindTexture(GL_TEXTURE_2D, black); one = 0;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &one); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    pGenBuffers(1, &ubo);
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &uboAlign);
    for (auto v : {std::make_pair(&bVao, &bVb), std::make_pair(&pVao, &pVb), std::make_pair(&sVao, &sVb), std::make_pair(&dVao, &dVb)}) {
        pGenVertexArrays(1, v.first); pBindVertexArray(*v.first);
        pGenBuffers(1, v.second); pBindBuffer(GL_ARRAY_BUFFER, *v.second);
        pEnableVertexAttribArray(0); pVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 36, (void *)0);
        pEnableVertexAttribArray(1); pVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 36, (void *)12);
        pEnableVertexAttribArray(2); pVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 36, (void *)20);
    }
    pBindVertexArray(pVao); pGenBuffers(1, &lVb); pBindBuffer(GL_ARRAY_BUFFER, lVb);
    pEnableVertexAttribArray(3); pVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, 4, (void *)0);
    if (!terrain(err)) return false;
    auto lines = [&](const char *file, const std::function<void(const char *)> &each) {
        std::string s = pak->text(file);
        for (size_t i = 0; i < s.size(); ) {
            size_t e = s.find('\n', i);
            if (e == std::string::npos) e = s.size();
            each(s.substr(i, e - i).c_str());
            if (progress) progress((float)e / s.size());
            i = e + 1;
        }
    };
    lines("units.tsv", [&](const char *l) {
        char n[96], m[128];
        float sc = 1, ht = 0, wide = .5f;
        if (sscanf(l, "%95[^\t]\t%127[^\t]\t%f\t%f\t%f", n, m, &sc, &ht, &wide) < 2) return;
        int k = model(m);
        if (k >= 0) { maker.looks[n] = (int)looks.size(); looks.push_back({k, sc, ht}); maker.wide.push_back(wide); maker.base.push_back(sc); }
    });
    auto more = [&](const std::string &key, const std::string &file, float sc) {
        if (file.size() < 3 || maker.looks.count(key)) return;
        int k = model(file);
        if (k >= 0) { maker.looks[key] = (int)looks.size(); looks.push_back({k, sc, 0}); }
    };
    auto cells = [](const char *l) { std::vector<std::string> o(1); for (; *l; l++) if (*l == '\t') o.emplace_back(); else o.back() += *l; return o; };
    lines("named.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 2) more(f[0], f[1], (float)atof(f[2].c_str())); });
    lines("deaths.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 4) more(f[3], f[3], (float)atof(f[4].c_str())); });
    lines("links.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 7) more(f[6] + "@" + f[7], f[6], (float)atof(f[7].c_str())); });
    lines("beams.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 3) more(f[2], f[2], (float)atof(f[3].c_str())); });
    lines("fx.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 6) { more(f[2] + "@" + f[5], f[2], (float)atof(f[5].c_str())); more(f[4] + "@" + f[6], f[4], (float)atof(f[6].c_str())); } });
    for (auto &l : looks) {                                       // how long each one lasts when it is shown once
        const Model &m = models[l.model];
        float len = 0;
        for (const char *n : {"birth", "stand", "death"}) for (auto &s : m.seq) if (s.name == n) { len += s.len; break; }
        maker.length.push_back(len ? len : m.seq.empty() ? 600 : m.seq[0].len);
    }
    lines("props.tsv", [&](const char *l) {
        char m[128];
        Prop p;
        if (sscanf(l, "%127[^\t]\t%f\t%f\t%f\t%f\t%f\t%d", m, &p.x, &p.y, &p.z, &p.turn, &p.scale, &p.fixed) != 7 || (p.model = model(m)) < 0) return;
        if (!p.fixed) p.z = height(p.x, p.y);
        props.push_back(p);
    });
    lines("lights.tsv", [&](const char *l) {
        std::string n(l, strcspn(l, "\t"));
        float v[31] = {};
        const char *q = l + n.size();
        for (int i = 0; i < 31 && *q; i++) { char *e; v[i] = strtof(q, &e); if (e == q) break; q = e; }
        if (v[24] <= 0) return;
        Light &t = lights[n];
        memcpy(t.v, v, sizeof t.v);
        for (int i : {3, 9, 15}) { float k = std::max(1e-6f, sqrtf(v[i] * v[i] + v[i + 1] * v[i + 1] + v[i + 2] * v[i + 2])); for (int j = 0; j < 3; j++) t.v[i + j] = v[i + j] / k; }
        float a[4] = {v[24], v[25] * v[25], v[26], v[27]}, b[4] = {v[24], v[25] * v[25], v[28], 0};
        memcpy(t.tone, a, 16); memcpy(t.ground, b, 16); memcpy(t.gloss, v + 29, 8);
    });
    lay();
    return true;
}
void Render::patch(std::vector<float> &v, std::vector<Stain> &to, const Splat &s, float px, float py, float turn, float scale, const float *hue, uint32_t who) const {     // ground pictures follow the ground in half-unit steps
    float x0 = std::min(s.box[0], s.box[1]) * scale, x1 = std::max(s.box[0], s.box[1]) * scale, y0 = std::min(s.box[2], s.box[3]) * scale, y1 = std::max(s.box[2], s.box[3]) * scale;
    int nx = std::max(1, std::min(48, (int)((x1 - x0) * 1.5f))), ny = std::max(1, std::min(48, (int)((y1 - y0) * 1.5f)));
    float c = cosf(turn), n = sinf(turn);
    Stain q{s.skin, (int)(v.size() / 9), 0, who};
    for (int j = 0; j < ny; j++) for (int i = 0; i < nx; i++) for (int k : {0, 1, 2, 1, 3, 2}) {
        float u = (i + (k & 1)) / (float)nx, w = (j + (k >> 1)) / (float)ny, lx = x0 + (x1 - x0) * u, ly = y0 + (y1 - y0) * w, x = px + lx * c - ly * n, y = py + lx * n + ly * c;
        for (float f : {x, y, height(x, y) + .03f, u, 1 - w, hue[0], hue[1], hue[2], hue[3]}) v.push_back(f);
    }
    q.count = (int)(v.size() / 9) - q.first;
    to.push_back(q);
}
void Render::lay() {
    std::vector<float> v;
    const float white[4] = {1, 1, 1, 1};
    for (auto &p : props) for (auto &s : models[p.model].splats) patch(v, stains, s, p.x, p.y, p.turn * 3.14159265f / 180, p.scale, white, 0xffffff);
    pBindBuffer(GL_ARRAY_BUFFER, sVb);
    if (!v.empty()) pBufferData(GL_ARRAY_BUFFER, v.size() * 4, v.data(), GL_STATIC_DRAW);
}
float Render::Keys::at(float ms, int w, int k) const {
    int a = std::max(0, std::min(n - 1, (int)(std::upper_bound(t, t + n, ms) - t) - 1)), b = std::min(a + 1, n - 1);
    float d = t[b] - t[a], u = d > 0 ? std::min(1.f, std::max(0.f, (ms - t[a]) / d)) : 0;
    return v[a * w + k] + (v[b * w + k] - v[a * w + k]) * u;
}
// New particles of one model for a stretch of time. `at` is the model's place, `bones` its posed bones.
static const float team[16][3] = {{1, 1, 1}, {.82f, .24f, .2f}, {.18f, .44f, .85f}, {.14f, .71f, .63f}, {.49f, .25f, .75f}, {.9f, .78f, .18f}, {.9f, .48f, .12f}, {.24f, .6f, .24f}, {.9f, .6f, .78f},
                                      {.29f, .31f, .72f}, {.6f, .64f, .68f}, {.12f, .42f, .36f}, {.54f, .35f, .2f}, {.66f, .85f, .42f}, {.23f, .25f, .28f}, {.76f, .28f, .56f}};
void Render::puff(const Model &m, Cloud &c, int seq, float ms, float len, const float *bones, const float *at, float size, float co, float si, float dt) {
    if (c.s.size() != m.dust.size()) { c.s.assign(m.dust.size(), {}); c.owed.assign(m.dust.size(), 0); c.last = -1; }
    if (c.seq != seq) { c.seq = seq; c.last = -1; }
    float was = c.last;
    c.last = ms; c.size = size;
    for (size_t i = 0; i < m.dust.size(); i++) {
        const Dust &d = m.dust[i];
        auto &l = c.s[i];
        const float *n = d.n;
        int born = 0;
        const Keys *r = seq >= 0 && d.rate[seq].n ? &d.rate[seq] : nullptr, *q = seq >= 0 && d.burst[seq].n ? &d.burst[seq] : nullptr;
        c.owed[i] += std::max(0.f, r ? r->at(ms) : n[30]) * dt;
        born = (int)c.owed[i]; c.owed[i] -= born;
        if (q) for (int k = 0; k < q->n; k++) { float t = q->t[k]; if (q->v[k] > 0 && (was <= ms ? t > was && t <= ms : t > was || t <= ms)) born += (int)q->v[k]; }
        born = std::min(born, (int)d.most - (int)l.size());
        if (specks > dustMost) born = std::min(born, 1);
        const float *b = bones + std::min<size_t>(d.bone, m.bones.size() - 1) * 12;
        for (; born > 0; born--) {
            auto pm = [&] { return any() * 2 - 1; };
            float p[3] = {0, 0, 0}, v[3];
            if (d.area == 1 || d.area == 3) { p[0] = pm() * n[31] / 2; p[1] = pm() * n[32] / 2; if (d.area == 3) p[2] = pm() * n[33] / 2; }
            else if (d.area == 2) { do { p[0] = pm(); p[1] = pm(); p[2] = pm(); } while (p[0] * p[0] + p[1] * p[1] + p[2] * p[2] > 1); for (float &f : p) f *= n[37]; }
            else if (d.area >= 4) { float a = any() * 6.2832f, k = n[38] + (n[37] - n[38]) * sqrtf(any()); p[0] = cosf(a) * k; p[1] = sinf(a) * k; if (d.area == 4) p[2] = pm() * n[33] / 2; }
            float ax = n[2] + pm() * n[4], ay = n[3] + pm() * n[5];
            v[0] = cosf(ax) * sinf(ay); v[1] = -sinf(ax); v[2] = cosf(ax) * cosf(ay);
            if (d.emit == 3) { do { v[0] = pm(); v[1] = pm(); v[2] = pm(); } while (v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 1); }
            if (d.emit == 1 || d.emit == 2) { float z = d.emit == 1 ? p[2] : 0, k = sqrtf(p[0] * p[0] + p[1] * p[1] + z * z); if (k > 1e-4f) { v[0] = p[0] / k; v[1] = p[1] / k; v[2] = z / k; } }
            float go = d.rand & 1 ? n[0] + (n[1] - n[0]) * any() : n[0];
            float a[3], w[3];
            for (int k = 0; k < 3; k++) { a[k] = (p[0] * b[k] + p[1] * b[3 + k] + p[2] * b[6 + k] + b[9 + k]) * size; w[k] = (v[0] * b[k] + v[1] * b[3 + k] + v[2] * b[6 + k]) * go * size; }
            Speck s;
            s.x = at[0] + a[0] * co - a[1] * si; s.y = at[1] + a[0] * si + a[1] * co; s.z = at[2] + a[2];
            s.vx = w[0] * co - w[1] * si; s.vy = w[0] * si + w[1] * co; s.vz = w[2];
            s.age = 0; s.life = std::max(.03f, d.rand & 2 ? n[6] + (n[7] - n[6]) * any() : n[6]);
            s.ks = d.rand & 4 ? any() : 0; s.kr = d.rand & 8 ? any() : 0; s.kc = d.rand & 16 ? any() : 0; s.frame = (int)(any() * d.cols * d.rows);
            l.push_back(s);
        }
    }
}
// Trails: every moving emitter drops points behind it, which drift, grow old and are cut off at a length or an age.
void Render::drag(const Model &m, Cloud &c, int seq, float ms, const float *bones, const float *at, float size, float co, float si, float dt) {
    if (c.t.size() != m.ribs.size()) c.t.assign(m.ribs.size(), {});
    c.ms = ms; c.size = size; c.seq = seq;
    for (size_t i = 0; i < m.ribs.size(); i++) {
        const Rib &r = m.ribs[i];
        Trail &t = c.t[i];
        const Keys *q = seq >= 0 ? &r.k[seq * 7] : nullptr;
        bool on = r.on != 0;
        if (q && q->n) { int j = (int)(std::upper_bound(q->t, q->t + q->n, ms) - q->t) - 1; on = q->v[std::max(0, j)] > .5f; }
        t.on = on;
        if (!on) continue;
        const float *b = bones + std::min<size_t>(r.bone, m.bones.size() - 1) * 12;
        float go = (q && q[2].n ? q[2].at(ms) : r.n[0]), v[3] = {cosf(r.n[1]) * sinf(r.n[2]), -sinf(r.n[1]), cosf(r.n[1]) * cosf(r.n[2])}, a[3], w[3];
        for (int k = 0; k < 3; k++) { a[k] = b[9 + k] * size; w[k] = (v[0] * b[k] + v[1] * b[3 + k] + v[2] * b[6 + k]) * go * size; }
        float wl = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]) + 1e-6f;
        Knot k{at[0] + a[0] * co - a[1] * si, at[1] + a[0] * si + a[1] * co, at[2] + a[2], w[0] * co - w[1] * si, w[0] * si + w[1] * co, w[2], (b[0] * co - b[1] * si) / wl, (b[0] * si + b[1] * co) / wl, b[2] / wl, 0};
        t.since += dt;
        if (t.k.size() < 2) { if (t.k.empty()) t.k.push_back(k); t.k.insert(t.k.begin(), k); t.since = 0; continue; }
        const Knot &l = t.k[1];                                                 // the point before the one that rides along with the emitter
        float far2 = (k.x - l.x) * (k.x - l.x) + (k.y - l.y) * (k.y - l.y) + (k.z - l.z) * (k.z - l.z);
        if (far2 > 25 * size * size + 9) { t.k.assign(2, k); continue; }              // it jumped: start afresh
        t.k[0] = k;
        if ((t.since > .03f && far2 > 1e-5f) || far2 > .04f) { t.k.insert(t.k.begin(), k); t.since = 0; }
        if (t.k.size() > 160) t.k.pop_back();
    }
}
// Turns the points of one trail, each with its share of the way from head to tail, into triangles.
void Render::strip(const Rib &r, int seq, float ms, float size, const float *tint, const std::vector<Knot> &k, const std::vector<float> &a, std::vector<float> &v) const {
    if (k.size() < 2) return;
    const float *n = r.n;
    const Keys *q = seq >= 0 ? &r.k[seq * 7] : nullptr;
    float w[3], col[3][4];
    for (int e = 0; e < 3; e++) w[e] = q && q[3].n ? q[3].at(ms, 3, e) : n[9 + e];
    for (int f = 0; f < 3; f++) for (int e = 0; e < 4; e++) col[f][e == 3 ? 3 : 2 - e] = q && q[4 + f].n ? q[4 + f].at(ms, 4, e) : (r.col[f] >> (e * 8) & 255) / 255.f;
    auto three = [](float u, float x, float y, float z, float mid) { return u < mid ? x + (y - x) * (mid > 0 ? u / mid : 1) : y + (z - y) * (mid < 1 ? (u - mid) / (1 - mid) : 0); };
    std::vector<float> row;
    for (size_t i = 0; i < k.size(); i++) {
        const Knot &p = k[i], &h = k[i ? i - 1 : 0], &l = k[std::min(i + 1, k.size() - 1)];
        float d[3] = {l.x - h.x, l.y - h.y, l.z - h.z}, e[3] = {p.x - eye[0], p.y - eye[1], p.z - eye[2]}, s[3];
        if (r.type == 1) { s[0] = p.sx; s[1] = p.sy; s[2] = p.sz; }
        else { s[0] = d[1] * e[2] - d[2] * e[1]; s[1] = d[2] * e[0] - d[0] * e[2]; s[2] = d[0] * e[1] - d[1] * e[0]; }
        float sl = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]), u = std::min(1.f, a[i]);
        if (sl < 1e-5f) { if (row.empty()) { s[0] = 1; s[1] = s[2] = 0; } else for (int c = 0; c < 3; c++) s[c] = row[row.size() - 8 + c]; } else for (float &c : s) c /= sl;
        float half = three(u, w[0], w[1], w[2], n[6]) * size * .5f;
        for (float c : {p.x, p.y, p.z, s[0], s[1], s[2], half, u}) row.push_back(c);
    }
    for (size_t i = 0; i + 1 < k.size(); i++) for (int c : {0, 1, 2, 1, 3, 2}) {
        const float *p = &row[(i + (c >> 1)) * 8];
        float g = c & 1 ? 1.f : -1.f, rgba[4];
        for (int e = 0; e < 4; e++) rgba[e] = three(p[7], col[0][e], col[1][e], col[2][e], e == 3 ? n[8] : n[7]) * tint[e];
        for (float x : {p[0] + p[3] * p[6] * g, p[1] + p[4] * p[6] * g, p[2] + p[5] * p[6] * g, (c & 1 ? n[13] : 0.f), p[7] * n[14], rgba[0], rgba[1], rgba[2], rgba[3]}) v.push_back(x);
    }
}
// ---------------------------------------------------------------- animation
typedef float V4 __attribute__((vector_size(16)));
typedef float V4u __attribute__((vector_size(16), aligned(4)));
typedef int I4 __attribute__((vector_size(16)));
static inline V4 all(float f) { return V4{f, f, f, f}; }
// out: what the graphics chip gets, 12 numbers for every bone; world: the bones in the model's own space, four rows of three each. Runs on two threads at once.
void Render::pose(const Model &m, const Seq *s, float ms, float *out, std::vector<float> &world, float reach) const {
    static thread_local std::vector<float> loc0;
    static thread_local std::vector<V4> big0;
    auto &loc = loc0; auto &big = big0;
    size_t n = m.bones.size();
    loc.resize(n * 10); world.resize(n * 12); big.resize(n * 4);
    for (size_t i = 0; i < n; i++) memcpy(&loc[i * 10], m.bones[i].rest, 40);
    if (s) for (auto &t : s->tr) {
        if (t.bone >= (int)n || !t.n) continue;
        int a = (int)(std::upper_bound(t.t, t.t + t.n, ms) - t.t) - 1;
        a = std::max(0, std::min(a, t.n - 1));
        int b = std::min(a + 1, t.n - 1), w = t.ch == 1 ? 4 : 3;
        float d = t.t[b] - t.t[a], u = d > 0 ? std::min(1.0f, std::max(0.0f, (ms - t.t[a]) / d)) : 0;
        const float *p = t.k + a * w, *q = t.k + b * w;
        float sg = 1;
        if (w == 4 && p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3] < 0) sg = -1;
        float *o = &loc[t.bone * 10 + (t.ch == 0 ? 0 : t.ch == 1 ? 3 : 7)], v = 1 - u;
        o[0] = p[0] * v + q[0] * sg * u; o[1] = p[1] * v + q[1] * sg * u; o[2] = p[2] * v + q[2] * sg * u;
        if (w == 4) o[3] = p[3] * v + q[3] * sg * u;
    }
    if (reach >= 0 && m.end >= 0) { float *o = &loc[m.end * 10]; o[0] = 0; o[1] = -reach; o[2] = 0; }      // a beam: its far end lies on what it hits
    for (size_t i = 0; i < n; i++) {
        const float *l = &loc[i * 10];
        float x = l[3], y = l[4], z = l[5], w = l[6], q = x * x + y * y + z * z + w * w;
        if (q > 0) { q = 1 / sqrtf(q); x *= q; y *= q; z *= q; w *= q; }
        float a[4][3] = {{(1 - 2 * (y * y + z * z)) * l[7], 2 * (x * y + z * w) * l[7], 2 * (x * z - y * w) * l[7]},      // rows: the axes, then the place
                         {2 * (x * y - z * w) * l[8], (1 - 2 * (x * x + z * z)) * l[8], 2 * (y * z + x * w) * l[8]},
                         {2 * (x * z + y * w) * l[9], 2 * (y * z - x * w) * l[9], (1 - 2 * (x * x + y * y)) * l[9]}, {l[0], l[1], l[2]}};
        V4 *o = &big[i * 4];
        int p = m.bones[i].parent;
        if (p >= 0 && p < (int)i) { const V4 *b = &big[p * 4]; for (int r = 0; r < 4; r++) o[r] = all(a[r][0]) * b[0] + all(a[r][1]) * b[1] + all(a[r][2]) * b[2]; o[3] += b[3]; }
        else for (int r = 0; r < 4; r++) o[r] = V4{a[r][0], a[r][1], a[r][2], 0};
        const float *v = m.bones[i].inv;
        V4 k[4];
        for (int r = 0; r < 4; r++) k[r] = all(v[r * 3]) * o[0] + all(v[r * 3 + 1]) * o[1] + all(v[r * 3 + 2]) * o[2];
        k[3] += o[3];
        V4 ab = __builtin_shuffle(k[0], k[1], I4{0, 4, 1, 5}), cd = __builtin_shuffle(k[2], k[3], I4{0, 4, 1, 5}), ef = __builtin_shuffle(k[0], k[1], I4{2, 6, 3, 7}), gh = __builtin_shuffle(k[2], k[3], I4{2, 6, 3, 7});
        V4u *e = (V4u *)(out + i * 12);                          // turned on its side: one row for each of x, y, z
        e[0] = __builtin_shuffle(ab, cd, I4{0, 1, 4, 5}); e[1] = __builtin_shuffle(ab, cd, I4{2, 3, 6, 7}); e[2] = __builtin_shuffle(ef, gh, I4{0, 1, 4, 5});
        float *g = &world[i * 12];
        for (int r = 0; r < 4; r++) { g[r * 3] = o[r][0]; g[r * 3 + 1] = o[r][1]; g[r * 3 + 2] = o[r][2]; }
    }
}

// ---------------------------------------------------------------- picture
float Render::height(float x, float y) const {
    if (hm.empty()) return 8;
    x = std::min(std::max(x, 0.0f), tw - 1.001f); y = std::min(std::max(y, 0.0f), th - 1.001f);
    int i = (int)x, j = (int)y;
    float u = x - i, v = y - j;
    const float *p = &hm[j * tw + i];
    return (p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[tw] * (1 - u) + p[tw + 1] * u) * v;
}
bool Render::project(float x, float y, float z, float &sx, float &sy) const {
    float o[4];
    for (int i = 0; i < 4; i++) o[i] = vp[i] * x + vp[4 + i] * y + vp[8 + i] * z + vp[12 + i];
    if (o[3] <= .01f) return false;
    sx = (o[0] / o[3] * .5f + .5f) * W; sy = (.5f - o[1] / o[3] * .5f) * H;
    return true;
}
bool Render::ground(float sx, float sy, float &x, float &y) const {
    float n[2] = {sx / W * 2 - 1, 1 - sy / H * 2}, o[4];
    for (int i = 0; i < 4; i++) o[i] = ivp[i] * n[0] + ivp[4 + i] * n[1] + ivp[8 + i] + ivp[12 + i];
    for (int i = 0; i < 3; i++) o[i] = o[i] / o[3] - eye[i];
    if (o[2] >= -1e-5f) return false;
    float k = (8 - eye[2]) / o[2];
    x = eye[0] + o[0] * k; y = eye[1] + o[1] * k;
    return true;
}
float Render::bodyHeight(const SUnit &u) const { return u.look < 0 ? 0.f : models[looks[u.look].model].hi[2] * looks[u.look].scale * u.scale; }
bool Render::anchor(int id, float &sx, float &sy, float *half) const {
    for (auto &u : shown) if (u.id == id) {
        float b = bodyHeight(u);
        if (half) *half = b / 2;
        return project(u.x, u.y, height(u.x, u.y) + u.h + b / 2, sx, sy);
    }
    return false;
}
int Render::pick(float sx, float sy, float slack) const {
    int best = 0;
    float bd = 1e9f;
    for (auto &u : shown) {
        if (u.anim == 'd' || u.look < 0 || u.noDraw) continue;
        float x, y, ex, ey, r = std::max(.5f, u.radius), z = height(u.x, u.y) + u.h + bodyHeight(u) * .4f;
        if (!project(u.x, u.y, z, x, y) || !project(u.x + r * 1.25f, u.y, z, ex, ey)) continue;
        float d = hypotf(x - sx, y - sy) / (std::max(H * .022f, fabsf(ex - x)) + slack);
        if (d < 1 && d < bd) { bd = d; best = u.id; }
    }
    return best;
}
double nowMs();
static float swing(float a, float b, float u) { float d = fmodf(b - a + 540, 360) - 180; return a + d * u; }
void Render::frame(const Scene &was, const Scene &is, float mixU, const Camera &c, int w, int h2) {
    W = std::max(1, w); H = std::max(1, h2);
    const float R = 3.14159265f / 180;
    shown = is.units;
    for (auto &q : shown) if (const SUnit *o = was.unit(q.id)) {                // between the two newest steps
        if (o->look != q.look || hypotf(o->x - q.x, o->y - q.y) > 3) continue;
        q.x = o->x + (q.x - o->x) * mixU; q.y = o->y + (q.y - o->y) * mixU; q.h = o->h + (q.h - o->h) * mixU; q.face = swing(o->face, q.face, mixU);
        if (o->anim == q.anim && o->age <= q.age) q.age = o->age + (q.age - o->age) * mixU;
    }
    float cp = cosf(c.pitch * R), sp = sinf(c.pitch * R), cy = cosf(c.yaw * R), sy = sinf(c.yaw * R);
    float f[3] = {cp * cy, cp * sy, -sp}, s[3] = {sy, -cy, 0}, u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0]};
    float floor = 0;                                              // the camera rides over the general level of the ground, not over every bump
    for (int i = -4; i <= 4; i++) for (int j = -4; j <= 4; j++) floor += height(c.x + i * 1.5f, c.y + j * 1.5f) / 81;
    if (glide < 0 || fabsf(floor - glide) > 4 || hypotf(c.x - eye[0] - f[0] * c.dist, c.y - eye[1] - f[1] * c.dist) > 12) glide = floor;
    glide += (floor - glide) * .15f;
    float to[3] = {c.x, c.y, glide + c.lift};
    for (int i = 0; i < 3; i++) eye[i] = to[i] - f[i] * c.dist;
    float view[16] = {s[0], u[0], -f[0], 0, s[1], u[1], -f[1], 0, s[2], u[2], -f[2], 0, 0, 0, 0, 1};
    for (int i = 0; i < 3; i++) view[12 + i] = -(view[i] * eye[0] + view[4 + i] * eye[1] + view[8 + i] * eye[2]);
    float t = 1 / tanf(c.fov * R / 2), zn = std::max(.5f, c.dist * .06f), zf = c.dist + 190, proj[16] = {t * H / W, 0, 0, 0, 0, t, 0, 0, 0, 0, (zf + zn) / (zn - zf), -1, 0, 0, 2 * zf * zn / (zn - zf), 0};
    pxPerUnit = t * H / 2 / c.dist;
    mul(proj, view, vp);
    invert(vp, ivp);
    Small::Use low(small, W, H);
    glClearColor(0, 0, 0, 1);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    drawn = triangles = 0;
    if (!is.world) return;
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    // ---- units: gather, pose, upload all bones at once, then draw
    struct Draw { const Model *m; float x, y, z, sc, co, si, h; int team; uint32_t rgb; size_t at; int seq; float ms; float hue[4]; };
    static std::vector<Draw> dr;
    static std::vector<uint8_t> bones;
    static std::vector<float> quad;
    dr.clear(); bones.clear(); quad.clear();
    double t0 = nowMs();
    auto blob = [&](float x, float y, float z, float r, float cr, float cg, float cb, float a, bool flat) {
        const float *ax = s, *ay = u, fx2[3] = {1, 0, 0}, fy2[3] = {0, 1, 0};
        if (flat) { ax = fx2; ay = fy2; }
        for (int k : {0, 1, 2, 1, 3, 2}) { float i = k & 1 ? 1.f : -1.f, j = k & 2 ? 1.f : -1.f; for (float v : {x + (ax[0] * i + ay[0] * j) * r, y + (ax[1] * i + ay[1] * j) * r, z + (ax[2] * i + ay[2] * j) * r, i, j, cr, cg, cb, a}) quad.push_back(v); }
    };
    static std::unordered_map<int, int> posed;                    // decorations of one kind move together
    static std::vector<int> fresh;                                // models whose bones are still to be worked out
    int used = 0;
    posed.clear(); muzzle.clear(); fresh.clear();
    static std::vector<float> ribV;                               // trails and beams, as triangles
    static std::vector<Lot> ribLots;
    ribV.clear(); ribLots.clear(); decals.clear();
    frameNo++; specks = 0;
    for (auto &q : clouds) for (auto &l : q.second.s) specks += (int)l.size();
    float now = (float)((is.t - (int64_t)((1 - mixU) * (is.t - was.t))) % 100000000), dt = lastT < 0 || now < lastT ? 0 : std::min(.12f, (now - lastT) / 1000);
    lastT = now;
    const float plainHue[4] = {1, 1, 1, 1};
    // want: name of the animation, variant: which of several, key: whose particles these are (0 = none)
    auto plan = [&](int mi, float x, float y, float z, float scale, float face, int team, const char *wn, int variant, float ms, bool loop, bool shared, int64_t key, const float *hue, uint32_t rgb, const float *aim = nullptr) -> int {
        float reach = -1, tilt = 0;
        if (aim) { float dx = aim[0] - x, dy = aim[1] - y, dz = aim[2] - z, flat = hypotf(dx, dy); reach = hypotf(flat, dz) / std::max(.01f, scale); tilt = atan2f(dz, flat); face = atan2f(dy, dx) / R; }
        float sx, sy2;
        const Model &m = models[mi];
        float wide = std::max(m.hi[0] - m.lo[0], m.hi[1] - m.lo[1]) * scale * pxPerUnit + 20 + (aim ? reach * scale * pxPerUnit : 0);
        for (auto &s : m.splats) wide = std::max(wide, std::max(fabsf(s.box[1] - s.box[0]), fabsf(s.box[3] - s.box[2])) * scale * pxPerUnit);
        if (!project(x, y, z, sx, sy2) || sx < -wide || sx > W + wide || sy2 < -wide || sy2 > H + wide + m.hi[2] * scale * pxPerUnit) return -1;
        size_t at = 0;
        int seq = -1, same = -1;
        const Seq *q = nullptr;
        auto known = posed.find(mi);
        if (shared && known != posed.end()) { same = known->second; const Job &k = *jobs[same]; at = k.at; seq = k.seq; ms = k.ms; }
        else {
            int n = 0;
            for (auto &k : m.seq) n += k.name == wn;
            if (n) { variant = abs(variant) % n; for (auto &k : m.seq) if (k.name == wn && !variant--) { q = &k; break; } }
            if (!q) {
                if (!strcmp(wn, "death") && !m.parts.empty()) return -1;
                if (!strcmp(wn, "once") || !strcmp(wn, "hold")) {                  // birth, then stand, then death; held: stand until told otherwise
                    bool hold = wn[0] == 'h';
                    loop = false;
                    const Seq *last = nullptr;
                    for (const char *t : {"birth", "stand", "death"}) if (!q) for (auto &k : m.seq) if (k.name == t) {
                        if (hold && *t == 's') { q = &k; loop = true; } else if (hold && *t == 'd') {} else if (ms < k.len) q = &k; else { ms -= k.len; last = &k; }
                        break;
                    }
                    if (!q && aim) for (auto &k : m.seq) if (k.name == "attack") { q = &k; loop = true; }      // beams that know only attacks
                    if (!q && last) { q = last; ms = q->len - 1; }
                }
                else for (auto &k : m.seq) if (k.name == "stand") { q = &k; loop = true; break; }
                if (!q && !m.seq.empty()) q = &m.seq[0];
            }
            if (q) ms = loop ? fmodf(ms, q->len) : std::min(ms, q->len - 1);
            seq = q ? (int)(q - m.seq.data()) : -1;
            at = (bones.size() + uboAlign - 1) / uboAlign * uboAlign;
            bones.resize(at + m.bones.size() * 48);
        }
        if (used == (int)jobs.size()) jobs.emplace_back(new Job);
        Job &o = *jobs[used];
        o.m = &m; o.mi = mi; o.x = x; o.y = y; o.z = z; o.scale = scale; o.face = face; o.tilt = tilt; o.reach = reach; o.ms = ms; o.team = team; o.shared = shared; o.aim = aim != nullptr; o.key = key; memcpy(o.hue, hue, 16);
        if (aim) memcpy(o.to, aim, 12);
        o.rgb = rgb; o.q = q; o.seq = seq; o.same = same; o.at = at;
        if (same < 0) { fresh.push_back(used); if (shared) posed[mi] = used; }
        return used++;
    };
    auto bend = [&](int i) {                                        // the bones of one model
        Job &o = *jobs[fresh[i]];
        float *mat = (float *)&bones[o.at];
        auto &world = o.world;
        pose(*o.m, o.q, o.ms, mat, world, o.reach);
        if (!o.aim) return;
        float c3 = cosf(o.tilt), s3 = sinf(o.tilt);                 // point it up or down
        for (size_t i = 0; i + 12 <= o.m->bones.size() * 12; i += 12) for (int r = 0; r < 4; r++) { float a = mat[i + 4 + r], b = mat[i + 8 + r]; mat[i + 4 + r] = a * c3 + b * s3; mat[i + 8 + r] = b * c3 - a * s3; }
        for (size_t i = 0; i + 3 <= world.size(); i += 3) { float a = world[i + 1], b = world[i + 2]; world[i + 1] = a * c3 + b * s3; world[i + 2] = b * c3 - a * s3; }
    };
    auto bendAll = [&] { crew.each((int)fresh.size(), bend); fresh.clear(); };
    auto show = [&](int job) -> const float * {                     // into the lists of what is drawn; returns where its bones are
        const Job &o = *jobs[job];
        const Model &m = *o.m;
        const int mi = o.mi, seq = o.seq;
        const float x = o.x, y = o.y, z = o.z, scale = o.scale, ms = o.ms, reach = o.reach, *hue = o.hue, *aim = o.aim ? o.to : nullptr, *bw = (o.same >= 0 ? *jobs[o.same] : o).world.data();
        const int team = o.team;
        const int64_t key = o.key;
        const uint32_t rgb = o.rgb;
        const size_t at = o.at;
        float a = (o.face + 90) * R, co = cosf(a), si = sinf(a);
        const float *tc = ::team[team & 15];
        uint32_t who = rgb ? (uint32_t)rgb & 0xffffff : (uint32_t)(tc[0] * 255) << 16 | (uint32_t)(tc[1] * 255) << 8 | (uint32_t)(tc[2] * 255);
        if (!m.splats.empty() && key && key < 1ll << 50 && hue[3] > 0) decals.push_back({mi, x, y, a, scale, {hue[0], hue[1], hue[2], hue[3]}, who});
        if (!m.parts.empty()) { dr.push_back({&m, x, y, z, scale, co, si, 0, team, rgb, at, seq, ms, {hue[0], hue[1], hue[2], hue[3]}}); }
        if (key && !m.ribs.empty()) {
            Cloud &c2 = clouds[key];
            if (c2.model != mi) { c2 = Cloud(); c2.model = mi; }
            c2.seen = frameNo;
            memcpy(c2.tint, hue, 16); c2.who = who;
            float place[3] = {x, y, z};
            if (!aim) drag(m, c2, seq, ms, bw, place, scale, co, si, dt);
            else for (auto &r : m.ribs) {                                           // the strips of a beam run straight from one end to the other
                const Keys *q = seq >= 0 ? &r.k[seq * 7] : nullptr;
                bool on = r.on != 0;
                if (q && q->n) { int j = (int)(std::upper_bound(q->t, q->t + q->n, ms) - q->t) - 1; on = q->v[std::max(0, j)] > .5f; }
                if (!on && !(r.on == 0 && (!q || !q->n))) continue;
                auto put = [&](const float *b) { float a0 = b[9] * scale, a1 = b[10] * scale; return Knot{x + a0 * co - a1 * si, y + a0 * si + a1 * co, z + b[11] * scale, 0, 0, 0, 1, 0, 0, 0}; };
                Knot from = put(bw + std::min<size_t>(r.bone, m.bones.size() - 1) * 12), to{aim[0], aim[1], aim[2], 0, 0, 0, 1, 0, 0, 0};
                if (hypotf(from.x - to.x, from.y - to.y) < .12f * reach * scale) from = Knot{x, y, z, 0, 0, 0, 1, 0, 0, 0};
                std::vector<Knot> k; std::vector<float> a;
                for (int i = 0; i <= 10; i++) { Knot g = from; g.x += (to.x - from.x) * i / 10; g.y += (to.y - from.y) * i / 10; g.z += (to.z - from.z) * i / 10; k.push_back(g); a.push_back(i / 10.f); }
                int first = (int)(ribV.size() / 9);
                strip(r, seq, ms, scale, hue, k, a, ribV);
                int count = (int)(ribV.size() / 9) - first;
                if (count) ribLots.push_back({&r.skin, first, count, (x - eye[0]) * f[0] + (y - eye[1]) * f[1] + (z - eye[2]) * f[2], who});
            }
        }
        if (key && !m.dust.empty()) {
            Cloud &c2 = clouds[key];
            if (c2.model != mi) { c2 = Cloud(); c2.model = mi; }
            c2.seen = frameNo;
            memcpy(c2.tint, hue, 16); c2.who = who;
            float place[3] = {x, y, z};
            puff(m, c2, seq, ms, 0, bw, place, scale, co, si, dt);
        }
        return bw;
    };
    for (size_t i = 0; i < props.size(); i++) { auto &p = props[i]; plan(p.model, p.x, p.y, p.z, p.scale, p.turn - 90, 0, "stand", 0, now, true, true, (1ll << 50) + (int64_t)i, plainHue, 0); }
    const int firstUnit = used;
    static std::vector<int> jobOf;
    jobOf.assign(shown.size(), -1);
    for (auto &q : shown) {
        if (q.look < 0 || q.noDraw) continue;
        const Look &l = looks[q.look];
        float g = height(q.x, q.y);
        bool dead = q.anim == 'd';
        float hue[4] = {q.tint[0], q.tint[1], q.tint[2], q.alpha};
        const char *wn = !q.act.empty() ? q.act.c_str() : dead ? "death" : q.anim == 'w' ? "walk" : q.anim == 'a' ? "attack" : "stand";
        float sink = dead && q.age > 4600 ? (q.age - 4600) / 1400 * .7f : 0;        // remains sink into the ground
        jobOf[&q - shown.data()] = plan(l.model, q.x, q.y, (dead && q.age > 400 && !q.air ? std::min(g + q.h, g) : g + q.h) - sink, l.scale * q.scale, q.face, q.team, wn, q.id, q.age, !dead && q.anim != 'a', false, q.id, hue, q.rgb);
    }
    bendAll();
    for (int i = 0; i < firstUnit; i++) show(i);
    for (auto &q : shown) {
        if (q.look < 0 || q.noDraw) continue;
        const Look &l = looks[q.look];
        const float g = height(q.x, q.y);
        const bool dead = q.anim == 'd', on = jobOf[&q - shown.data()] >= 0;
        const float *world = on ? show(jobOf[&q - shown.data()]) : nullptr;
        if (on && !dead) {                                           // where its weapons are right now
            const Model &m = models[l.model];
            float a = (q.face + 90) * R, co = cosf(a), si = sinf(a), sc = l.scale * q.scale;
            for (auto i = m.place.lower_bound("ref_weapon"); i != m.place.end() && !i->first.compare(0, 10, "ref_weapon"); ++i) if (i->second < (int)m.bones.size()) {
                const float *b = world + i->second * 12 + 9;
                auto &z = muzzle[q.id];
                for (float v : {q.x + (b[0] * co - b[1] * si) * sc, q.y + (b[0] * si + b[1] * co) * sc, g + q.h + b[2] * sc}) z.push_back(v);
            }
        }
        if (!shadowOn && on && !dead) blob(q.x, q.y, g + .04f, q.radius * 1.5f, 0, 0, 0, q.h > 1 ? -.3f : -.5f, true);
        if (on && q.selected) { float r = q.owner == is.human ? .15f : q.owner ? 1.f : .95f, gr = q.owner == is.human ? 1.f : q.owner ? .15f : .85f; blob(q.x, q.y, g + .06f, q.radius * 1.45f + .12f, r, gr, .12f, 9, true); }
    }
    const int firstThing = used;
    for (auto &q : is.things) {
        if (q.look < 0) continue;
        const Look &l = looks[q.look];
        float x = q.x, y = q.y, h3 = q.h;
        if (q.beam) {
            float z = height(x, y) + h3, to[3] = {q.tx, q.ty, height(q.tx, q.ty) + q.th}, age2 = std::max(0.f, q.age - (1 - mixU) * (is.t - was.t));
            for (auto &o : was.things) if (o.id == q.id && !q.aim) { to[0] = o.tx + (q.tx - o.tx) * mixU; to[1] = o.ty + (q.ty - o.ty) * mixU; break; }
            auto z2 = muzzle.find(q.unit);
            if (z2 != muzzle.end()) { size_t n = z2->second.size() / 3, k = (size_t)(q.id / 2) % n; x = z2->second[k * 3]; y = z2->second[k * 3 + 1]; z = z2->second[k * 3 + 2]; }
            else if (q.unit) for (auto &o : shown) if (o.id == q.unit) { x = o.x; y = o.y; z = height(x, y) + o.h + bodyHeight(o) * .6f; break; }
            if (q.aim) for (auto &o : shown) if (o.id == q.aim) { to[0] = o.x; to[1] = o.y; to[2] = height(o.x, o.y) + o.h + bodyHeight(o) * .45f; break; }
            float hue[4] = {q.tint[0], q.tint[1], q.tint[2], q.alpha};
            plan(l.model, x, y, z, l.scale, 0, q.team, !q.act.empty() ? q.act.c_str() : q.loop ? "hold" : "once", (int)q.id, age2, false, false, q.id, hue, q.rgb, to);
            continue;
        }
        if (q.unit) for (auto &o : shown) if (o.id == q.unit) { x = o.x; y = o.y; h3 += q.spot == 'o' ? bodyHeight(o) + .2f : q.spot == 'c' ? bodyHeight(o) * .45f : q.spot == 'h' ? bodyHeight(o) * .85f : q.spot == 'w' ? bodyHeight(o) * .55f : q.spot == 'g' ? -o.h : 0; break; }
        float hue[4] = {q.tint[0], q.tint[1], q.tint[2], q.alpha}, age = q.age - (1 - mixU) * (is.t - was.t);
        plan(l.model, x, y, height(x, y) + h3, l.scale * q.scale, q.face, q.team, !q.act.empty() ? q.act.c_str() : q.loop ? "stand" : "once", (int)q.id, std::max(0.f, age), q.loop, false, q.id, hue, q.rgb);
    }
    for (auto &m : is.missiles) {
        float x = m.x, y = m.y, h3 = m.h;
        for (auto &o : was.missiles) if (o.id == m.id) { x = o.x + (x - o.x) * mixU; y = o.y + (y - o.y) * mixU; h3 = o.h + (h3 - o.h) * mixU; break; }
        float z = height(x, y) + h3;
        if (m.look >= 0) plan(looks[m.look].model, x, y, z, looks[m.look].scale, m.dir, m.team, "stand", 0, now, true, false, (1ll << 52) + m.id, plainHue, 0);
        else blob(x, y, z, .3f, 1.f, .8f, .45f, .8f, false);
    }
    bendAll();
    for (int i = firstThing; i < used; i++) show(i);
    double t1 = nowMs();
    spent[0] += t1 - t0;
    static std::vector<Lot> lots;
    static std::vector<float> v, lows;                             // corners of all particles; how far above the ground each is
    const float edgeX = t * H / W, edgeY = t;
    crew.begin([&] {                                               // moves the particles and makes their corners while this thread draws the solid things
        lots = ribLots; v = ribV;
        lows.clear();
        specks = 0;
        for (auto i = clouds.begin(); i != clouds.end(); ) {
            Cloud &cl = i->second;
            const Model &m = models[cl.model];
            bool alive = cl.seen == frameNo;
            for (size_t k = 0; k < cl.s.size(); k++) {
                const Dust &d = m.dust[k];
                const float *n = d.n;
                auto &l = cl.s[k];
                float slow = std::max(0.f, 1 - n[9] * dt), sz = cl.size, depth = 0, soft = d.type == 5 || d.type == 8 ? 0 : (d.skin.bits >> 8) * .00083f;      // seen from above, less height makes up the same depth
                const int first = (int)(v.size() / 9);
                int seen = 0;
                if (l.empty()) continue;
                v.resize((first + l.size() * 6) * 9); lows.resize(v.size() / 9);
                float *to = &v[first * 9], *ground = &lows[first], ca[3][4], cd[3][4];
                for (int f2 = 0; f2 < 3; f2++) for (int e = 0; e < 4; e++) { float x = (d.col[f2] >> (e * 8) & 255) / 255.f, y = (d.col[3 + f2] >> (e * 8) & 255) / 255.f; ca[f2][e] = x; cd[f2][e] = y - x; }
                const float tu = 1.f / d.cols, tv = 1.f / d.rows;
                for (size_t j = 0; j < l.size(); ) {
                    Speck &p = l[j];
                    p.age += dt;
                    if (p.age >= p.life) { p = l.back(); l.pop_back(); continue; }
                    p.vz += n[8] * sz * dt; p.vx *= slow; p.vy *= slow; p.vz *= slow;
                    p.x += p.vx * dt; p.y += p.vy * dt; p.z += p.vz * dt;
                    if (d.flags & 2) { float g = height(p.x, p.y); if (p.z < g) { p.z = g; p.vz = fabsf(p.vz) * .35f; p.vx *= .5f; p.vy *= .5f; } }
                    float a = p.age / p.life;
                    auto three = [&](float x, float y, float z, float mid) { return a < mid ? x + (y - x) * (mid > 0 ? a / mid : 1) : y + (z - y) * (mid < 1 ? (a - mid) / (1 - mid) : 0); };
                    auto pair = [&](int at, float u2, float mid) { float q[3]; for (int e = 0; e < 3; e++) q[e] = n[at + e] + (n[at + 3 + e] - n[at + e]) * u2; return three(q[0], q[1], q[2], mid); };
                    float size = pair(18, p.ks, n[10]) * sz * .5f, rot = pair(24, p.kr, n[13]), col[4];
                    for (int e = 0; e < 4; e++) {
                        float q[3];
                        for (int f2 = 0; f2 < 3; f2++) q[f2] = ca[f2][e] + cd[f2][e] * p.kc;
                        col[e == 3 ? 3 : 2 - e] = three(q[0], q[1], q[2], e == 3 ? n[12] : n[11]);
                    }
                    for (int e = 0; e < 3; e++) col[e] *= cl.tint[e];
                    col[3] *= cl.tint[3];
                    j++;
                    if (size <= .002f || col[3] <= .004f) continue;
                    float ax[3], ay[3], co = rot ? cosf(rot) : 1, si = rot ? sinf(rot) : 0, wx = size, wy = size, cx = p.x, cy2 = p.y, cz = p.z;
                    if (d.type == 5 || d.type == 8) { ax[0] = co; ax[1] = si; ax[2] = 0; ay[0] = -si; ay[1] = co; ay[2] = 0; cz = std::max(cz, height(cx, cy2) + .05f); }     // flat on the ground
                    else if (d.type == 1 || d.type == 6) {          // drawn out along its way
                        float vl = sqrtf(p.vx * p.vx + p.vy * p.vy + p.vz * p.vz);
                        if (vl < 1e-4f) continue;
                        ay[0] = p.vx / vl; ay[1] = p.vy / vl; ay[2] = p.vz / vl;
                        float e2[3] = {p.x - eye[0], p.y - eye[1], p.z - eye[2]};
                        ax[0] = ay[1] * e2[2] - ay[2] * e2[1]; ax[1] = ay[2] * e2[0] - ay[0] * e2[2]; ax[2] = ay[0] * e2[1] - ay[1] * e2[0];
                        float al = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
                        if (al < 1e-4f) continue;
                        for (float &q : ax) q /= al;
                        wy = size * std::max(.3f, n[40]);
                        if (d.flags & 0x40000) wy = std::min(wy, std::max(size, vl * p.age));                                 // the tail does not reach back behind its origin
                        cx -= ay[0] * wy * .5f; cy2 -= ay[1] * wy * .5f; cz -= ay[2] * wy * .5f;
                    }
                    else for (int e = 0; e < 3; e++) { ax[e] = s[e] * co + u[e] * si; ay[e] = u[e] * co - s[e] * si; }
                    depth += (p.x - eye[0]) * f[0] + (p.y - eye[1]) * f[1] + (p.z - eye[2]) * f[2];
                    specks++; seen++;
                    {                                               // out of the picture on one side
                        float r = (wx + wy) * 1.1f, cw = vp[3] * cx + vp[7] * cy2 + vp[11] * cz + vp[15], px = vp[0] * cx + vp[4] * cy2 + vp[8] * cz + vp[12], py = vp[1] * cx + vp[5] * cy2 + vp[9] * cz + vp[13];
                        if (fabsf(px) > cw + r * (edgeX + 1) || fabsf(py) > cw + r * (edgeY + 1)) continue;
                    }
                    int f3 = p.frame, grid = d.cols * d.rows;
                    if (grid > 1 && !(d.flags & 0x10000)) {
                        int a1 = d.frames & 255, b1 = d.frames >> 8 & 255, b2 = d.frames >> 16 & 255, a2 = d.frames >> 24 & 255;
                        float cut = n[39];
                        f3 = cut > 0 && a < cut ? (int)(a1 + (b1 - a1 + .999f) * a / cut) : (int)((cut > 0 ? a2 : a1) + ((cut > 0 ? b2 : b1) - (cut > 0 ? a2 : a1) + .999f) * (cut < 1 ? (a - std::max(0.f, cut)) / (1 - std::max(0.f, cut)) : 0));
                    } else if (grid > 1 && d.frames) { int lo2 = std::min(d.frames & 255, d.frames >> 8 & 255), hi2 = std::max(d.frames & 255, d.frames >> 8 & 255); if (hi2 > lo2) f3 = lo2 + p.frame % (hi2 - lo2 + 1); }
                    f3 = std::max(0, std::min(grid - 1, f3));
                    float u0 = (f3 % d.cols) * tu, v0 = (f3 / d.cols) * tv;
                    float floor = 0;
                    bool near_ = false;
                    if (soft > 0) { floor = height(cx, cy2); near_ = cz - (wx + wy) * 1.1f < floor + soft; }
                    for (int q : {0, 1, 2, 1, 3, 2}) {
                        float i2 = q & 1 ? wx : -wx, j2 = q & 2 ? wy : -wy;
                        to[0] = cx + ax[0] * i2 + ay[0] * j2; to[1] = cy2 + ax[1] * i2 + ay[1] * j2; to[2] = cz + ax[2] * i2 + ay[2] * j2;
                        to[3] = u0 + (q & 1 ? tu : 0); to[4] = v0 + (q & 2 ? 0 : tv); to[5] = col[0]; to[6] = col[1]; to[7] = col[2]; to[8] = col[3];
                        *ground++ = near_ ? (to[2] - floor) / soft - 1 : 0;
                        to += 9;
                    }
                }
                v.resize(to - v.data()); lows.resize(v.size() / 9);
                int count = (int)(v.size() / 9) - first;
                if (count) lots.push_back({&d.skin, first, count, d.type == 5 ? 1e9f : depth / seen, cl.who});
                alive |= !l.empty();
            }
            for (size_t k = 0; k < cl.t.size(); k++) {                          // trails
                const Rib &r = m.ribs[k];
                Trail &t = cl.t[k];
                if (t.k.empty()) continue;
                bool gone = cl.seen != frameNo || !t.on;
                t.off = gone ? t.off + dt : 0;
                float slow = std::max(0.f, 1 - r.n[5] * dt), life = std::max(.05f, r.n[3]), fade = 1, most = r.cull ? (cl.seq >= 0 && r.k[cl.seq * 7 + 1].n ? r.k[cl.seq * 7 + 1].at(cl.ms) : r.n[12]) * cl.size : 0;
                for (size_t j = gone ? 0 : 1; j < t.k.size(); j++) {
                    Knot &p = t.k[j];
                    p.age += dt; p.vz += r.n[4] * cl.size * dt; p.vx *= slow; p.vy *= slow; p.vz *= slow;
                    p.x += p.vx * dt; p.y += p.vy * dt; p.z += p.vz * dt;
                }
                while (!t.k.empty() && t.k.back().age > life) t.k.pop_back();
                if (gone && (most > 0 || life > 1.5f)) { fade = 1 - t.off / .4f; if (fade <= 0) t.k.clear(); }       // nothing feeds it any more
                if (t.k.size() < 2) { if (gone) t.k.clear(); alive |= !t.k.empty(); continue; }
                alive = true;
                std::vector<Knot> way; std::vector<float> share;
                float run = 0;
                for (size_t j = 0; j < t.k.size(); j++) {
                    Knot p = t.k[j];
                    if (j) {
                        const Knot &h = way.back();
                        float d = sqrtf((p.x - h.x) * (p.x - h.x) + (p.y - h.y) * (p.y - h.y) + (p.z - h.z) * (p.z - h.z));
                        if (most > 0 && run + d >= most) { float z = d > 0 ? (most - run) / d : 0; p.x = h.x + (p.x - h.x) * z; p.y = h.y + (p.y - h.y) * z; p.z = h.z + (p.z - h.z) * z; way.push_back(p); share.push_back(1); t.k.resize(std::min(t.k.size(), j + 2)); break; }
                        if (d < 1e-4f && j + 1 < t.k.size()) continue;
                        run += d;
                    }
                    way.push_back(p); share.push_back(most > 0 ? run / most : p.age / life);
                }
                if (most <= 0 && life > 1.5f && run > 0) { float z = 0; for (size_t j = 0; j < way.size(); j++) { if (j) z += hypotf(hypotf(way[j].x - way[j - 1].x, way[j].y - way[j - 1].y), way[j].z - way[j - 1].z); share[j] = std::max(share[j], z / std::max(run, .01f) * std::min(1.f, way.back().age / life + .3f)); } }
                float tint[4] = {cl.tint[0], cl.tint[1], cl.tint[2], cl.tint[3] * fade};
                int first = (int)(v.size() / 9);
                strip(r, cl.seq, cl.ms, cl.size, tint, way, share, v);
                int count = (int)(v.size() / 9) - first;
                if (count) lots.push_back({&r.skin, first, count, (way[0].x - eye[0]) * f[0] + (way[0].y - eye[1]) * f[1] + (way[0].z - eye[2]) * f[2], cl.who});
            }
            if (alive) ++i; else i = clouds.erase(i);
        }
    });
    // ---- light and shadow
    static const Light plain = {{.45f, .45f, .5f, .48f, -.48f, -.73f, 1, 1, 1, -.6f, -.6f, -.53f, .5f, .5f, .55f, 0, .7f, -.71f, .25f, .25f, .25f, .7f, .7f, .7f}, {1.5f, 4, 1, 1}, {1.5f, 4, 1, 0}};
    auto li = lights.find(is.light);
    const Light &light = li != lights.end() ? li->second : plain;
    {
        const float *d = light.v + 3;
        float up[3] = {0, 1, 0}, r[3] = {d[1] * up[2] - d[2] * up[1], d[2] * up[0] - d[0] * up[2], d[0] * up[1] - d[1] * up[0]}, n = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        for (float &q : r) q /= n;
        float b[3] = {r[1] * d[2] - r[2] * d[1], r[2] * d[0] - r[0] * d[2], r[0] * d[1] - r[1] * d[0]};
        float e = std::min(60.f, c.dist * .62f), deep = e * 2.2f, mid[3] = {c.x, c.y + e * .12f, glide}, texel = 2 * e / shadowSize;
        float mx = r[0] * mid[0] + r[1] * mid[1] + r[2] * mid[2], my = b[0] * mid[0] + b[1] * mid[1] + b[2] * mid[2], mz = d[0] * mid[0] + d[1] * mid[1] + d[2] * mid[2];
        mx = floorf(mx / texel) * texel; my = floorf(my / texel) * texel;                   // whole texels, so edges do not crawl while scrolling
        float m[16] = {r[0] / e, b[0] / e, d[0] / deep, 0, r[1] / e, b[1] / e, d[1] / deep, 0, r[2] / e, b[2] / e, d[2] / deep, 0, -mx / e, -my / e, -mz / deep, 1};
        memcpy(svp, m, sizeof m);
    }
    auto daylight = [&](unsigned pr, const float *tone) {
        const float s2 = shadowSize / 4096.f, half[16] = {s2, 0, 0, 0, 0, s2, 0, 0, 0, 0, .5f, 0, s2, s2, .5f, 1};     // a smaller shadow uses a corner of the picture
        float m[16];
        mul(half, svp, m);
        pUniformMatrix4fv(where(pr, "svp"), 1, GL_FALSE, m);
        pUniform3fv(where(pr, "lamp"), 8, light.v);
        pUniform4fv(where(pr, "tone"), 1, tone);
        pUniform1i(where(pr, "shade"), 10);
        pUniform1i(where(pr, "shadows"), shadowOn);
        pActiveTexture(GL_TEXTURE10); glBindTexture(GL_TEXTURE_2D, shadowTex); pActiveTexture(GL_TEXTURE0);
    };
    if (!dr.empty()) {
        bones.resize(bones.size() + 768 * 16);                    // the last model may read past its own bones
        pBindBuffer(GL_UNIFORM_BUFFER, ubo);
        pBufferData(GL_UNIFORM_BUFFER, bones.size(), bones.data(), GL_STREAM_DRAW);
    }
    static std::vector<const Draw *> kind;                       // solid things in any order: all of one kind after each other
    kind.clear();
    for (auto &d : dr) kind.push_back(&d);
    std::stable_sort(kind.begin(), kind.end(), [](const Draw *a, const Draw *b) { return a->m < b->m; });
    const Draw *held = nullptr;
    if (shadowOn) {
        pBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
        glViewport(0, 0, shadowSize, shadowSize);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(2, 4);
        pUseProgram(progS);
        pUniformMatrix4fv(where(progS, "vp"), 1, GL_FALSE, svp);
        pUniform1i(where(progS, "tex"), 0); pUniform1i(where(progS, "ta"), 4);
        int la = where(progS, "at"), lt = where(progS, "turn"), ln = where(progS, "num"), lk = where(progS, "kind");
        for (size_t i = 0, n; i < kind.size(); i = n) {
            const Model *m = kind[i]->m;
            for (n = i + 1; n < kind.size() && kind[n]->m == m; n++) {}
            pBindVertexArray(m->vao);
            for (auto &p : m->parts) {
                if (p.blend > 1 || (p.bits & 1)) continue;
                const float *l = p.lay[p.bits & 64 ? 2 : 0];
                float nu[8] = {0, 0, 0, 0, l[4], l[5], 0, 0};
                pUniform4fv(ln, 2, nu); pUniform3i(lk, (int)p.blend, (int)p.bits, (int)l[0]);
                if (p.blend || (p.bits & 512)) { pActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, p.t[4]); pActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p.t[0]); }
                for (size_t k = i; k < n; k++) {
                    const Draw &d = *kind[k];
                    if (d.hue[3] < .5f) continue;
                    if (held != &d) { held = &d; pBindBufferRange(GL_UNIFORM_BUFFER, 0, ubo, d.at, 768 * 16); pUniform4f(la, d.x, d.y, d.z, d.sc); pUniform4f(lt, d.co, d.si, d.h, 0); }
                    glDrawElements(GL_TRIANGLES, p.count, GL_UNSIGNED_SHORT, (void *)(size_t)(p.first * 2));
                }
            }
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
        small.target(W, H);
    }

    // ---- ground
    auto inSight = [&](const Patch &q) {                             // a piece of 8 by 8 within the picture
        int out[5] = {};
        for (int i = 0; i < 8; i++) {
            float at[3] = {q.x + (i & 1 ? 8 : 0), q.y + (i & 2 ? 8 : 0), i & 4 ? 17.f : 3.f}, r[4];
            for (int k = 0; k < 4; k++) r[k] = vp[k] * at[0] + vp[4 + k] * at[1] + vp[8 + k] * at[2] + vp[12 + k];
            out[0] += r[0] < -r[3]; out[1] += r[0] > r[3]; out[2] += r[1] < -r[3]; out[3] += r[1] > r[3]; out[4] += r[3] < 0;
        }
        for (int o : out) if (o == 8) return false;
        return true;
    };
    auto pieces = [&](const std::vector<Patch> &l, int set) {      // neighbours in one go
        int first = 0, count = 0;
        auto go = [&] { if (count) glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, (void *)(size_t)(first * 4)); triangles += count / 3; count = 0; };
        for (auto &q : l) if ((set < 0 || q.set == set) && inSight(q)) { if (count && first + count == q.first) count += q.count; else { go(); first = q.first; count = q.count; } }
        go();
    };
    auto land_ = [&](unsigned pr, const float *tone) {             // what all programs of the ground need
        pUseProgram(pr);
        pUniformMatrix4fv(where(pr, "vp"), 1, GL_FALSE, vp);
        pUniform4f(where(pr, "dim"), (float)(tw - 1), (float)(th - 1), 1, 1); pUniform4fv(where(pr, "lie"), 1, land.lie);
        pUniform3fv(where(pr, "eye"), 1, eye); pUniform3fv(where(pr, "mist"), 1, land.mist); pUniform3fv(where(pr, "haze"), 1, land.haze); pUniform3fv(where(pr, "sky"), 1, land.sky);
        pUniform1f(where(pr, "time"), fmodf(now / 1000, 4400));
        daylight(pr, tone);
    };
    auto hold = [&](unsigned pr, std::initializer_list<const char *> n, const unsigned *t) { int i = 0; for (const char *k : n) { pUniform1i(where(pr, k), i); pActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, t[i]); i++; } pActiveTexture(GL_TEXTURE0); };
    land_(progT, light.ground);
    pUniform1i(where(progT, "g"), 0); pUniform1i(where(progT, "b"), 1); pUniform1i(where(progT, "ma"), 8); pUniform1i(where(progT, "mb"), 9);
    pUniform1i(where(progT, "fine"), fine && land.bump); pUniform2fv(where(progT, "gloss"), 1, light.gloss);
    for (int k = 0; k < 2; k++) { pActiveTexture(GL_TEXTURE8 + k); glBindTexture(GL_TEXTURE_2D, mask[k]); }
    pActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D_ARRAY, land.bump); pActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D_ARRAY, land.colour);
    for (int set = 7; set >= 0; set--) {
        pUniform1iv(where(progT, "floors"), 8, land.floors + set * 8);
        pBindVertexArray(tVao); pieces(patches, set);
    }
    if (cVao) {                                                   // cliffs: the floor first, then the wall over it
        pBindVertexArray(cVao); pieces(cliffs, -1);
        land_(progC, light.tone);
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glDepthMask(GL_FALSE);
        for (size_t k = 0; k < land.rock.size(); k++) { hold(progC, {"cd", "cn", "cs", "ce"}, land.rock[k].t); pUniform4fv(where(progC, "num"), 1, land.rock[k].num); pieces(cliffs, (int)k); }
        glDepthMask(GL_TRUE); glDisable(GL_BLEND);
    }
    if (wVao && land.lava.size() > 2) {
        const auto *l = &land.lava[0];
        float lay[12] = {l[0].n[0], l[0].n[1], l[2].n[0], 0, l[1].n[0], l[1].n[1], 0, 0, l[2].n[4], l[2].n[5], l[2].n[6], l[2].n[7]};
        unsigned t[4] = {l[0].t[0], l[2].t[0], l[2].t[1], l[2].t[2]};
        land_(progL, light.tone);
        hold(progL, {"la", "lr", "le", "ln"}, t);
        pUniform4fv(where(progL, "lay"), 3, lay); pUniform4f(where(progL, "way"), l[0].n[2], l[0].n[3], l[1].n[2], l[1].n[3]);
        pBindVertexArray(wVao);
        for (auto &q : land.pools) if (q.lava) glDrawArrays(GL_TRIANGLES, q.first, q.count);
    }
    auto flood = [&] {                                            // water lies over everything solid in it
        if (!wVao || !land.ripple) return;
        land_(progW, light.ground);
        pUniform1i(where(progW, "rip"), 0); glBindTexture(GL_TEXTURE_2D_ARRAY, land.ripple);
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glDepthMask(GL_FALSE);
        pBindVertexArray(wVao);
        for (auto &q : land.pools) if (!q.lava) { pUniform4fv(where(progW, "col"), 1, q.col); pUniform4fv(where(progW, "num"), 1, q.num); pUniform2fv(where(progW, "rim"), 1, q.rim); glDrawArrays(GL_TRIANGLES, q.first, q.count); }
        glDepthMask(GL_TRUE); glDisable(GL_BLEND);
    };
    pActiveTexture(GL_TEXTURE0);
    float day[3];
    for (int k = 0; k < 3; k++) day[k] = light.v[k] + light.v[6 + k] * .62f + light.v[12 + k] * .35f + light.v[18 + k] * .25f;
    int pk = where(progP, "kind"), pb = where(progP, "bright"), pl = where(progP, "lay"), pw = where(progP, "team"), pr = where(progP, "rim");
    auto soft = [&](const float *tone) {                          // ready to draw particles or ground pictures
        pUseProgram(progP);
        pUniformMatrix4fv(where(progP, "vp"), 1, GL_FALSE, vp);
        pUniform1i(where(progP, "tex"), 0); pUniform1i(where(progP, "ta"), 1); pUniform1i(where(progP, "tb"), 2); pUniform1i(where(progP, "te"), 3); pUniform1i(where(progP, "tn"), 4);
        pUniform3f(where(progP, "day"), day[0], day[1], day[2]); pUniform4fv(where(progP, "tone"), 1, tone);
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glDepthMask(GL_FALSE);
    };
    auto wear = [&](const Skin &q, uint32_t who) {
        if (q.blend == 4) glBlendFunc(GL_ZERO, GL_SRC_COLOR); else if (q.blend == 5) glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR); else glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        pUniform3i(pk, (int)q.blend, (int)(q.bits & 255), 0); pUniform2f(pb, q.bright, q.gain); pUniform4fv(pl, 4, q.lay); pUniform3f(pw, (who >> 16 & 255) / 255.f, (who >> 8 & 255) / 255.f, (who & 255) / 255.f);
        for (int i = 3; i >= 0; i--) if (!i || (i == 1 && q.bits & 2) || (i == 2 && q.bits & 8) || (i == 3 && q.bits & 16)) { pActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, q.t[i]); }
        if (q.bits & 32) { pUniform4fv(pr, 4, q.rim); pActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, q.tn); }
        pActiveTexture(GL_TEXTURE0);
    };
    if (decals.size() != laid.size() || (!decals.empty() && memcmp(decals.data(), laid.data(), decals.size() * sizeof(Decal)))) {       // marks of the script: built again only when something changed
        laid = decals;
        marks.clear();
        std::vector<float> v;
        for (auto &d : laid) for (auto &s : models[d.model].splats) patch(v, marks, s, d.x, d.y, d.turn, d.scale, d.hue, d.who);
        pBindBuffer(GL_ARRAY_BUFFER, dVb);
        pBufferData(GL_ARRAY_BUFFER, v.size() * 4, v.data(), GL_DYNAMIC_DRAW);
    }
    if (!stains.empty() || !marks.empty()) {
        soft(light.ground);
        glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(-1, -2);
        for (auto *l : {&stains, &marks}) {
            pBindVertexArray(l == &stains ? sVao : dVao);
            for (auto &q : *l) { wear(q.skin, q.who); glDrawArrays(GL_TRIANGLES, q.first, q.count); }
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthMask(GL_TRUE); glDisable(GL_BLEND);
    }
    pUseProgram(progB);
    pUniformMatrix4fv(where(progB, "vp"), 1, GL_FALSE, vp);
    pBindVertexArray(bVao);
    auto quads = [&](bool shade) {
        static std::vector<float> o;
        o.clear();
        for (size_t i = 0; i < quad.size(); i += 54) if ((quad[i + 8] < 0 || quad[i + 8] > 8) == shade) o.insert(o.end(), quad.begin() + i, quad.begin() + i + 54);
        if (o.empty()) return;
        pBindBuffer(GL_ARRAY_BUFFER, bVb);
        pBufferData(GL_ARRAY_BUFFER, o.size() * 4, o.data(), GL_STREAM_DRAW);
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glDepthMask(GL_FALSE);
        glDrawArrays(GL_TRIANGLES, 0, (int)(o.size() / 9));
        glDepthMask(GL_TRUE); glDisable(GL_BLEND);
    };
    glDepthFunc(GL_LEQUAL);
    quads(true);

    double t2 = nowMs();
    spent[2] += t2 - t1;
    if (!dr.empty()) {
        pUseProgram(progU);
        pUniformMatrix4fv(where(progU, "vp"), 1, GL_FALSE, vp);
        pUniform3f(where(progU, "eye"), eye[0], eye[1], eye[2]);
        static const char *slot[7] = {"tex", "tn", "ts", "te", "ta", "tb", "tf"};
        for (int i = 0; i < 7; i++) pUniform1i(where(progU, slot[i]), i);
        daylight(progU, light.tone);
        int la = where(progU, "at"), lt = where(progU, "turn"), lc = where(progU, "team"), ln = where(progU, "num"), lk = where(progU, "kind"), lh = where(progU, "hue"), l1 = where(progU, "turns"), l2 = where(progU, "move"), l3 = where(progU, "lay"), l4 = where(progU, "rim");
        auto unit = [&](const Draw &d) {                            // where it stands, its bones and colours
            pBindBufferRange(GL_UNIFORM_BUFFER, 0, ubo, d.at, 768 * 16);
            pUniform4f(la, d.x, d.y, d.z, d.sc); pUniform4f(lt, d.co, d.si, d.h, 0);
            const float *k = team[d.team & 15];
            float own[3] = {(d.rgb >> 16 & 255) / 255.f, (d.rgb >> 8 & 255) / 255.f, (d.rgb & 255) / 255.f};
            if (d.rgb) k = own;
            pUniform4f(lc, k[0], k[1], k[2], 1);
            pUniform4fv(lh, 1, d.hue);
        };
        auto paint = [&](const Draw &d, const Part &p, size_t pi, bool pictures) {      // what one part is made of
            float nu[8] = {p.num[0], p.num[1], p.share, 0, 1, 1, 0, 0}, lay[5][14];
            memcpy(lay, p.lay, sizeof lay);
            if (p.moves) for (auto &q : d.m->slides) if (q.part == (int)pi && q.seq == d.seq) {      // lights up, fades or slides with the animation
                if (q.which == 16) nu[2] = q.k.at(d.ms);
                else if (q.which < 5) lay[q.which][3] = q.k.at(d.ms);
                else if (q.which >= 8 && q.which < 13) { lay[q.which - 8][6] = q.k.at(d.ms, 2, 0); lay[q.which - 8][7] = q.k.at(d.ms, 2, 1); }
                else if (q.which >= 24 && q.which < 29) lay[q.which - 24][9] = q.k.at(d.ms);
                else if (q.which >= 32 && q.which < 37) lay[q.which - 32][8] = q.k.at(d.ms);
                else if (q.which >= 40 && q.which < 45) { lay[q.which - 40][4] = q.k.at(d.ms, 2, 0); lay[q.which - 40][5] = q.k.at(d.ms, 2, 1); }
            }
            float tu[20], mo[20], la5[20], ri[20];
            for (int i = 0; i < 5; i++) {                           // tiles and turn about the middle of the picture
                const float *l = lay[i], co = l[8] ? cosf(l[8]) : 1, si = l[8] ? sinf(l[8]) : 0, half = l[8] ? .5f : 0;
                float t[4] = {co * l[4], -si * l[5], si * l[4], co * l[5]}, m2[4] = {l[6] + half - half * (co - si), l[7] + half - half * (si + co), l[2], l[9]}, y[4] = {l[0], l[1], l[3], p.big[i]};
                memcpy(tu + i * 4, t, 16); memcpy(mo + i * 4, m2, 16); memcpy(la5 + i * 4, y, 16); memcpy(ri + i * 4, l + 10, 16);
            }
            pUniform4fv(l1, 5, tu); pUniform4fv(l2, 5, mo); pUniform4fv(l3, 5, la5); pUniform4fv(ln, 2, nu);
            if (!pictures) return;
            pUniform4fv(l4, 5, ri);
            pUniform3i(lk, (int)p.blend, (int)p.bits, (int)p.num[2] | (int)p.num[3] << 8);
            for (int i = 6; i >= 0; i--) if (!i || (p.bits & 4u << i)) { pActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, p.t[i]); }
            pActiveTexture(GL_TEXTURE0);
        };
        auto when = [&](const Draw &d, const Part &p) { return p.blend > 1 ? 2 : p.blend == 1 || d.hue[3] < .99f ? 1 : 0; };      // a see-through unit is drawn with the see-through surfaces
        held = nullptr;
        for (size_t i = 0, n; i < kind.size(); i = n) {           // solid surfaces
            const Model *m = kind[i]->m;
            for (n = i + 1; n < kind.size() && kind[n]->m == m; n++) {}
            pBindVertexArray(m->vao);
            for (size_t k = i; k < n; k++) if (kind[k]->hue[3] >= .99f) for (auto &p : m->parts) if (!p.blend) { drawn++; break; }
            for (size_t pi = 0; pi < m->parts.size(); pi++) {
                auto &p = m->parts[pi];
                if (p.blend) continue;
                bool first = true;
                for (size_t k = i; k < n; k++) {
                    const Draw &d = *kind[k];
                    if (when(d, p)) continue;
                    if (first || p.moves) paint(d, p, pi, first);
                    first = false;
                    if (held != &d) { held = &d; unit(d); }
                    glDrawElements(GL_TRIANGLES, p.count, GL_UNSIGNED_SHORT, (void *)(size_t)(p.first * 2));
                    triangles += p.count / 3;
                }
            }
        }
        for (int pass = 1; pass < 3; pass++) {                     // see-through ones, glowing ones on top: these in their order
            if (pass == 1) { flood(); pUseProgram(progU); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
            else { glBlendFunc(GL_ONE, GL_ONE); glDepthMask(GL_FALSE); }
            int way = 0;                                           // how the last one was mixed in
            for (auto &d : dr) {
                if (d.hue[3] < .01f) continue;
                bool any = false;
                for (size_t pi = 0; pi < d.m->parts.size(); pi++) {
                    auto &p = d.m->parts[pi];
                    if (when(d, p) != pass) continue;
                    if (!any) { any = true; pBindVertexArray(d.m->vao); unit(d); }
                    int w2 = p.blend == 4 || p.blend == 5 ? p.blend : 0;
                    if (pass == 2 && w2 != way) { way = w2; if (way == 4) glBlendFunc(GL_ZERO, GL_SRC_COLOR); else if (way == 5) glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR); else glBlendFunc(GL_ONE, GL_ONE); }
                    paint(d, p, pi, true);
                    glDrawElements(GL_TRIANGLES, p.count, GL_UNSIGNED_SHORT, (void *)(size_t)(p.first * 2));
                    triangles += p.count / 3;
                }
            }
        }
        glDepthMask(GL_TRUE); glDisable(GL_BLEND);
    }
    // ---- particles: drawn back to front
    {
        double t3 = nowMs();
        crew.wait();
        spent[1] += nowMs() - t3; spent[3] += t3 - t2;
        if (!lots.empty()) {
            std::stable_sort(lots.begin(), lots.end(), [](const Lot &a, const Lot &b) { return a.far_ > b.far_; });
            soft(light.tone);
            pBindVertexArray(pVao);
            pBindBuffer(GL_ARRAY_BUFFER, pVb);
            pBufferData(GL_ARRAY_BUFFER, v.size() * 4, v.data(), GL_STREAM_DRAW);
            lows.resize(v.size() / 9);
            pBindBuffer(GL_ARRAY_BUFFER, lVb);
            pBufferData(GL_ARRAY_BUFFER, lows.size() * 4, lows.data(), GL_STREAM_DRAW);
            for (auto &l : lots) { wear(*l.skin, l.who); glDrawArrays(GL_TRIANGLES, l.first, l.count); }
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_TRUE); glDisable(GL_BLEND);
        }
    }
    pUseProgram(progB);
    pBindVertexArray(bVao);
    quads(false);
    pBindVertexArray(0);
}
