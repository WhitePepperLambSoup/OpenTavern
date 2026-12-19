// World renderer: terrain, decorations, animated units, missiles.
#include "render.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <zlib.h>

#ifdef __clang__                                                  // four numbers out of two fours
#define PICK4(a, b, ...) __builtin_shufflevector(a, b, __VA_ARGS__)
#else
#define PICK4(a, b, ...) __builtin_shuffle(a, b, I4{__VA_ARGS__})
#endif
#define X(T, n) T p##n;
GLF(X)
GLMORE(X)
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
#define X(T, n) p##n = (T)gp("gl" #n);
    GLMORE(X)
#undef X
#ifdef GL_PHONE
    pQueryCounter = nullptr;                                    // a chip that works in tiles has no times for parts of a picture
#endif
    return true;
}

// ---------------------------------------------------------------- pack
double nowMs();
unsigned glScreen = 0;
bool Pak::open(const std::string &path) {
    file = path;
    if (!(fp = openData(path.c_str()))) return false;
    setvbuf(fp, nullptr, _IONBF, 0);                            // entries are read whole: the small buffer in between only costs (1 KB a call on the Switch)
    uint8_t h[12];
    if (fread(h, 1, 12, fp) != 12 || (memcmp(h, "PAK1", 4) && memcmp(h, "PAK2", 4))) return false;
    const uint32_t two = h[3] == '2' ? 4 : 0;                      // the older kind knew no compression
    uint32_t n, hs;
    memcpy(&n, h + 4, 4); memcpy(&hs, h + 8, 4);
    if (hs > 64u << 20) return false;
    std::vector<uint8_t> t(hs);
    if (fread(t.data(), 1, hs, fp) != hs) return false;
    size_t p = 0;
    for (uint32_t i = 0; i < n && p + 2 <= hs; i++) {
        uint16_t l; uint32_t at, sz, full;
        memcpy(&l, &t[p], 2);
        if (p + 10 + two + l > hs) return false;
        std::string k((const char *)&t[p + 2], l);
        memcpy(&at, &t[p + 2 + l], 4); memcpy(&sz, &t[p + 6 + l], 4); memcpy(&full, &t[p + 6 + two + l], 4);
        p += 10 + two + l;
        if (full > 256u << 20) return false;
        f[k] = {12ull + hs + at, sz, full};
    }
    return true;
}
static std::vector<uint8_t> unpacked(const uint8_t *p, const Pak::Entry &e) {
    if (e.size == e.full) return std::vector<uint8_t>(p, p + e.size);
    std::vector<uint8_t> o(e.full);
    uLongf n = e.full;
    if (uncompress(o.data(), &n, p, e.size) != Z_OK || n != e.full) o.clear();
    return o;
}
std::vector<uint8_t> Pak::get(const std::string &n) const {
    auto i = f.find(n);
    if (i == f.end()) return {};
    {
        std::unique_lock<std::mutex> l(m);
        auto c = coming.find(n);
        if (c != coming.end()) {
            if (!ready.count(n) && !playing && c->second < done + 64) {          // it will be there in a moment
                double t = nowMs();
                hungry++; cv.notify_all();
                cv.wait(l, [&] { return over || ready.count(n) || !coming.count(n); });
                hungry--;
                late += nowMs() - t;
            }
            coming.erase(n);
            auto r = ready.find(n);
            if (r != ready.end()) {
                auto d = std::move(r->second);
                ready.erase(r);
                held -= d.size();
                cv.notify_all();
                return d;
            }
            alone++;
        }
    }
    const Entry &e = i->second;
    std::vector<uint8_t> d(e.size);
    fseek(fp, (long)e.at, SEEK_SET);
    if (fread(d.data(), 1, d.size(), fp) != d.size()) return {};
    got += d.size();
    return e.size == e.full ? d : unpacked(d.data(), e);
}
void Pak::ahead(std::vector<std::string> names) {
    stop();
    list.clear();
    for (auto &n : names) if (has(n)) list.push_back(n);
    std::sort(list.begin(), list.end(), [this](const std::string &a, const std::string &b) { return f[a].at < f[b].at; });
    coming.clear(); ready.clear(); order.clear(); held = done = 0; quit = over = false;
    for (size_t i = 0; i < list.size(); i++) coming[list[i]] = i;
    th.start([this] { run(); }, 2, 0x20000, true);
    if (!th.joinable()) { over = true; coming.clear(); done = list.size(); }       // then each is read when it is needed
}
void Pak::run() {
#ifdef __SWITCH__
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2D);               // below everything else on this core
#endif
    FILE *q = openData(file.c_str());
    if (q) setvbuf(q, nullptr, _IONBF, 0);
    std::vector<uint8_t> b;
    for (size_t i = 0, j; q && i < list.size(); i = j) {
        {
            std::unique_lock<std::mutex> l(m);
            cv.wait(l, [this] { return quit || hungry || held < 96u << 20; });
            if (quit) break;
            while (i < list.size() && !coming.count(list[i])) done = ++i;
            if (i == list.size()) break;
        }
        const uint64_t a = f[list[i]].at, most = playing ? 256u << 10 : 4u << 20;
        uint64_t e = a + f[list[i]].size;
        for (j = i + 1; j < list.size(); j++) { const Entry &k = f[list[j]]; if (k.at > e + 65536 || k.at + k.size > a + most) break; e = k.at + k.size; }
        b.resize(e - a);
        double t = nowMs();
        fseek(q, (long)a, SEEK_SET);
        const bool ok = fread(b.data(), 1, b.size(), q) == b.size();
        card += nowMs() - t;
        if (ok) got += b.size();
        for (size_t k = i; k < j; k++) {
            const std::string &n = list[k];
            { std::lock_guard<std::mutex> l(m); if (quit) break; if (!coming.count(n)) { done = k + 1; continue; } }
            t = nowMs();
            std::vector<uint8_t> d;
            if (ok) d = unpacked(&b[f[n].at - a], f[n]);
            unpack += nowMs() - t;
            std::lock_guard<std::mutex> l(m);
            if (d.empty()) coming.erase(n);                        // whoever needs it reads it again
            else if (coming.count(n)) { held += d.size(); ready[n] = std::move(d); order.push_back({k, n}); }
            done = k + 1;
            cv.notify_all();
        }
    }
    if (q) fclose(q);
    std::lock_guard<std::mutex> l(m);
    over = true;
    for (auto i = coming.begin(); i != coming.end(); ) if (ready.count(i->first)) ++i; else i = coming.erase(i);
    done = list.size();
    cv.notify_all();
}
bool Pak::next(std::string &n, int wait) {
    std::unique_lock<std::mutex> l(m);
    if (wait && order.empty() && !over) cv.wait_for(l, std::chrono::milliseconds(wait), [this] { return over || !order.empty(); });
    while (!order.empty()) { n = order.front().second; order.pop_front(); if (ready.count(n)) return true; }
    return false;
}
size_t Pak::passed() const { std::lock_guard<std::mutex> l(m); return order.empty() ? done : order.front().first; }
void Pak::stop() { { std::lock_guard<std::mutex> l(m); quit = true; } cv.notify_all(); if (th.joinable()) th.join(); }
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
uniform vec3 lamp[8]; uniform vec4 tone; uniform sampler2DShadow shade; uniform vec4 soft;   // ambient; key, fill, back as direction and colour; key highlight; soft: how far the four looks into the shadow picture are apart
float sun(vec4 q) {
    vec3 c = vec3(q.xy, q.z - 0.0012);
    return (texture(shade, c + soft.xxz) + texture(shade, c + soft.yxz) + texture(shade, c + soft.xyz) + texture(shade, c + soft.yyz)) * 0.25;
}
vec3 lit(vec3 n, float s) { return lamp[0] + lamp[2] * max(dot(n, -lamp[1]), 0.0) * s + lamp[4] * max(dot(n, -lamp[3]), 0.0) + lamp[6] * max(dot(n, -lamp[5]), 0.0); }
vec3 film(vec3 c) { c *= tone.x; return c * (1.0 + c / tone.y) / (1.0 + c); }
)"
static const char *VS_U = R"(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec4 n; layout(location=2) in vec2 t; layout(location=3) in uvec4 b; layout(location=4) in vec4 w; layout(location=5) in vec4 g; layout(location=6) in vec2 t2;
layout(std140) uniform Bones { vec4 m[768]; };
uniform mat4 vp, svp; uniform vec4 at; uniform vec4 turn; uniform vec4 num[2];      // position + scale; cos, sin, height, -
invariant gl_Position;
out vec2 uv; out vec2 uw; out vec3 nn; out vec3 gg; out vec3 bb; out vec3 wp; out vec4 sp;
vec3 spin(vec3 k) { return vec3(k.x * turn.x - k.y * turn.y, k.x * turn.y + k.y * turn.x, k.z); }
void main() {
    vec4 q = vec4(p, 1.0); uvec4 j = b * 3u;
    vec4 x = w.x * m[j.x] + w.y * m[j.y] + w.z * m[j.z] + w.w * m[j.w];
    vec4 y = w.x * m[j.x + 1u] + w.y * m[j.y + 1u] + w.z * m[j.z + 1u] + w.w * m[j.w + 1u];
    vec4 z = w.x * m[j.x + 2u] + w.y * m[j.y + 2u] + w.z * m[j.z + 2u] + w.w * m[j.w + 2u];
    wp = spin(vec3(dot(x, q), dot(y, q), dot(z, q)) * at.w) + at.xyz + vec3(0.0, 0.0, turn.z);
    nn = spin(vec3(dot(x.xyz, n.xyz), dot(y.xyz, n.xyz), dot(z.xyz, n.xyz))); gg = spin(vec3(dot(x.xyz, g.xyz), dot(y.xyz, g.xyz), dot(z.xyz, g.xyz))); bb = cross(nn, gg) * n.w;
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
#ifdef GL_PHONE                                                // the same language with another first line, and it wants to know how exact numbers are
    static const std::string first = "#version 330 core", es = "#version 300 es\nprecision highp float; precision highp int; precision mediump sampler2D; precision mediump sampler2DArray; precision highp sampler2DShadow;";
    std::string vs = es + (v + first.size()), fs = es + (f + first.size());
    v = vs.c_str(); f = fs.c_str();
#endif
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
// The programs made at the start, the ones that matter most at the end: "tavern ... kinds=1" lists what the surfaces in the pack ask for.
static const uint32_t USUAL[] = {0x200079, 0x200051, 0x20001c, 0x200039, 0x20005a, 0x20001a, 0x200014, 0x200059, 0x200011, 0x20004a, 0x200019, 0x20000a, 0x1822, 0x1c61, 0x1879, 0x1922, 0x1a78, 0x1838, 0x1842, 0x2258, 0x1862, 0x1802, 0x2278, 0x3258, 0x2002, 0x1258, 0x1278, 0x38, 0x2018, 0x3278, 0x2038,
    paint::NONE | 3, paint::NONE | 2, paint::NONE | 1, paint::NONE};
static unsigned blocks(uint32_t f) {                              // how the pictures in the pack are compressed; 4 is for phones, made by tools/pack_phone.py
    return f == 1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT : f == 2 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : f == 4 ? 0x93B0 : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
}
unsigned Render::texture(const std::string &n, int *ow, int *oh) {
    auto i = tex.find(n);
    if (i != tex.end()) { if (ow) *ow = i->second.w; if (oh) *oh = i->second.h; glBindTexture(GL_TEXTURE_2D, i->second.id); return i->second.id; }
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
            pCompressedTexImage2D(GL_TEXTURE_2D, lv, blocks(f), w, h, 0, sz, p);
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
void Render::fill(int id, const std::string &n) {                  // makes a model that is only a name so far
    Model &m = models[id];
    if (m.here) return;
    m.here = true;
    m.raw = pak->get(n);
    if (m.raw.size() < 36 || memcmp(m.raw.data(), "MDL9", 4)) { broken++; m.raw.clear(); return; }
    const uint8_t *p = m.raw.data() + 4;
    auto u32 = [&] { uint32_t v; memcpy(&v, p, 4); p += 4; return v; };
    memcpy(m.lo, p, 12); memcpy(m.hi, p + 12, 12); p += 24;
    uint32_t nv = u32(), ni = u32();
    pGenVertexArrays(1, &m.vao); pBindVertexArray(m.vao);
    const uint8_t *corners = p;
    m.corners = (int)nv;
    pGenBuffers(1, &m.vb); pBindBuffer(GL_ARRAY_BUFFER, m.vb); p += nv * 36;
    const uint16_t *order = (const uint16_t *)p;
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
        q.both = q.bits & 1024; q.bits &= ~1024u;
        for (auto &o : m.parts) if (!q.blend && !o.blend && o.count == q.count && !memcmp(order + o.first, order + q.first, q.count * 2)) q.again = true;
        m.parts.push_back(q);
    }
    for (uint32_t k = u32(); k--; ) { Level l; memcpy(&l.error, p, 4); p += 4; l.at.resize(m.parts.size() * 2); memcpy(l.at.data(), p, l.at.size() * 4); p += l.at.size() * 4; m.levels.push_back(std::move(l)); }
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
        if (s.bits & 32) { memcpy(s.rim, p, 64); p += 64; s.tn = *p ? texture("t/" + std::string((const char *)p)) : white; p += 48; if (s.tn == white) s.bits &= ~32u; }
        kind(s); };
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
    {                                                            // the corners, and behind them what each surface is made of
        std::vector<char> slip(m.parts.size());
        for (auto &s : m.slides) slip[s.part] |= (s.which >= 8 && s.which < 13) || s.which >= 32;
        m.stuff = (nv * 36 + uboAlign - 1) / uboAlign * uboAlign;
        std::vector<uint8_t> all(m.stuff + m.parts.size() * stuffStep());
        memcpy(all.data(), corners, nv * 36);
        for (size_t i = 0; i < m.parts.size(); i++) { kind(m, i, slip, corners, order); paint::Stuff s; stuff(m.parts[i], m.parts[i].lay, m.parts[i].share, s); memcpy(&all[m.stuff + i * stuffStep()], &s, sizeof s); }
        pBindBuffer(GL_ARRAY_BUFFER, m.vb); pBufferData(GL_ARRAY_BUFFER, all.size(), all.data(), GL_STATIC_DRAW);
    }
    auto end = m.place.find("beam end");
    if (end != m.place.end()) m.end = end->second;
}
// What program a surface needs. slip: its pictures move by themselves.
void Render::kind(const Model &m, size_t pi, const std::vector<char> &slip, const uint8_t *corners, const uint16_t *order) {
    using namespace paint;
    Part &p = const_cast<Model &>(m).parts[pi];
    uint32_t k = p.blend == 1 ? SEE : p.blend ? ADD : 0, b = p.bits;
    if (p.blend > 3 || (p.blend > 1 && b & 512)) k |= NONE;
    if (b & 1) k |= PLAIN;
    k |= b & (8 | 16 | 32 | 64 | 128 | 256 | 512);
    if (slip[pi]) k |= SPLIT;
    const bool used[5] = {true, (b & 32) != 0, (b & 64) != 0, (b & 256) != 0, (b & 128) != 0};
    for (int i = 0; i < 5; i++) if (used[i]) {
        const float *l = p.lay[i];
        int h = (int)l[2];
        if (h & 1 || memcmp(l + 4, p.lay[0] + 4, 20)) k |= SPLIT;
        if (h & 12 || l[10] > .5f || (!i && h & 2) || (i & 1 && l[1] > 2.5f && l[1] < 3.5f)) k |= RARE;
        if (!i && l[0] > 1.5f && !(k & (PLAIN | ADD))) k |= RARE;
    }
    bool one = true;
    for (uint32_t i = p.first; i < p.first + p.count && one; i++) one = corners[order[i] * 36 + 24] == 255;
    if (one) k |= ONE;
    p.key = k & NONE ? (uint32_t)NONE : Shop::plain(k);
    p.cast = p.blend > 1 || b & 1 ? -1 : (one ? 1 : 0) | (p.blend || b & 512 ? 2 : 0);
    if (p.prog < 0) wanted[p.key]++;
    if (ready) p.prog = shop.find(p.key);
}
void Render::kind(Skin &q) {
    using namespace paint;
    const uint32_t b = q.bits;
    uint32_t k = DUST | (q.blend == 0 ? D_CUT : q.blend == 1 ? D_SEE : D_ADD) | (b & 1 ? D_PLAIN : 0) | (b & 2 ? D_MASK : 0) | (b & 8 ? D_MASK2 : 0) | (b & 16 ? D_GLOW : 0) | (b & 32 ? D_RARE : 0);
    const bool used[4] = {true, (b & 2) != 0, (b & 8) != 0, (b & 16) != 0};
    for (int i = 0; i < 4; i++) if (used[i] && (int)q.lay[i * 4 + 2] & 384) k |= D_RARE;
    q.key = q.blend > 3 ? (uint32_t)NONE : k;
    wanted[q.key]++;
    if (ready) q.prog = shop.find(q.key);
}
// The numbers of one surface as its program wants them.
void Render::stuff(const Part &p, const float lay[5][14], float share, paint::Stuff &o) const {
    memset(&o, 0, sizeof o);
    const uint32_t b = p.bits;
    const bool used[5] = {true, (b & 32) != 0, (b & 64) != 0, (b & 256) != 0, (b & 128) != 0};
    o.num[0] = std::max(4.f, p.num[0]); o.num[1] = b & 16 ? p.num[1] : 0; o.num[2] = (float)((int)p.num[2] & 255); o.num[3] = share * (p.blend > 1 && !(b & 1) ? .8f : 1);
    for (int i = 0; i < 5; i++) {                                   // tiles and turn about the middle of the picture
        const float *l = lay[i], co = l[8] ? cosf(l[8]) : 1, si = l[8] ? sinf(l[8]) : 0, half = l[8] ? .5f : 0;
        const int h = (int)l[2];
        const bool mask = i == 2 || i == 4, back = h & 2;
        float t[4] = {co * l[4], -si * l[5], si * l[4], co * l[5]};
        memcpy(o.tu[i], t, 16);
        o.mo[i][0] = l[6] + half - half * (co - si); o.mo[i][1] = l[7] + half - half * (si + co); o.mo[i][2] = (float)(h & 1); o.mo[i][3] = !mask && l[0] > 1.5f;
        o.pick[i][mask ? l[0] < .5f ? 0 : l[0] < 2.5f ? 3 : l[0] < 3.5f ? 0 : l[0] < 4.5f ? 1 : 2 : l[0] < 2.5f ? 3 : l[0] < 3.5f ? 0 : l[0] < 4.5f ? 1 : 2] = 1;
        const bool fold = back && i;
        o.amt[i][0] = fold ? -l[3] : l[3]; o.amt[i][1] = (fold ? l[3] : 0) + l[9]; o.amt[i][2] = h & 16 ? 1.f : 1e9f; o.amt[i][3] = p.big[i];
        if (!used[i]) { o.amt[i][0] = o.amt[i][3] = 0; o.amt[i][1] = mask ? 1.f : 0.f; }
        o.rim[i][0] = l[10] < .5f ? 1 : l[11]; o.rim[i][1] = l[10] < .5f ? 1 : l[10] > 1.5f ? l[13] : l[12]; o.rim[i][2] = l[10] < .5f ? 1 : l[10] > 1.5f ? l[12] : l[13];
        for (int a = 0; a < 2; a++) { o.lim[i][a] = h & 4 << a ? .004f : -1e9f; o.lim[i][2 + a] = h & 4 << a ? .996f : 1e9f; }
        o.odd[i][0] = back ? -1.f : 1.f; o.odd[i][1] = back ? 1.f : 0.f;
    }
    for (int g = 0; g < 2; g++) {
        const int i = g ? 3 : 1;
        const float w = lay[i][1];
        float *h = o.how[g];
        h[0] = 1;
        if (!used[i]) continue;
        if (w < 1.5f) { h[0] = 0; h[1] = w < .5f ? 1.f : 2.f; } else if (w < 3.5f) { h[2] = 1; o.odd[i][2] = w > 2.5f; } else h[3] = 1;
    }
    o.how[2][0] = b & 4 && lay[0][1] > 3.5f; o.how[2][1] = b & 2 ? 0.f : 1.f; o.how[2][2] = b & 2 ? 1.f : 0.f;
    const int gloss = (int)p.num[3] & 15;
    o.sp[gloss < 3 ? 3 : gloss == 3 ? 0 : gloss == 4 ? 1 : 2] = 1; o.sq[0] = gloss > 1; o.sq[1] = (float)((int)p.num[3] >> 4 & 1);
    const float *l = p.lay[b & 64 ? 2 : 0];
    const int ch = (int)l[0];
    o.hole[0][!(b & 64) || ch == 1 || ch == 2 ? 3 : ch == 4 ? 1 : ch == 5 ? 2 : 0] = 1; o.hole[1][0] = l[4]; o.hole[1][1] = l[5];
}
#ifdef GL_PHONE
// Does the chip really read compressed layers? Some take them without an error and then show black. Looks at the smallest level of every layer.
static bool readable(unsigned layers, int many, int level) {
    static int good = -1;
    if (good >= 0) return good;
    std::string err;
    unsigned p = glProgram("#version 330 core\nvoid main() { gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0); }",
                           "#version 330 core\nuniform sampler2DArray g; uniform int lv; out vec4 o; void main() { o = vec4(texelFetch(g, ivec3(0, 0, int(gl_FragCoord.x)), lv).rgb, 1.0); }", err), fb, tex, va;
    if (!p) return good = 1;
    GLint was = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &was);
    glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, many, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    pGenFramebuffers(1, &fb); pBindFramebuffer(GL_FRAMEBUFFER, fb); pFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    pGenVertexArrays(1, &va); pBindVertexArray(va);
    glViewport(0, 0, many, 1); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST);
    pUseProgram(p); pUniform1i(pGetUniformLocation(p, "g"), 0); pUniform1i(pGetUniformLocation(p, "lv"), level);
    pActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D_ARRAY, layers);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    std::vector<uint8_t> o(many * 4);
    glReadPixels(0, 0, many, 1, GL_RGBA, GL_UNSIGNED_BYTE, o.data());
    good = 0;
    for (int i = 0; i < many * 4; i++) if (i % 4 != 3 && o[i] > 3) good = 1;
    pBindFramebuffer(GL_FRAMEBUFFER, was); glDeleteFramebuffers(1, &fb); glDeleteTextures(1, &tex); pBindVertexArray(0); glDeleteVertexArrays(1, &va); glDeleteProgram(p);
    return good;
}
#endif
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
        size_t sz = f == 5 ? (size_t)w * h * 4 : (size_t)std::max(1u, (w + 3) / 4) * std::max(1u, (h + 3) / 4) * (f == 1 ? 8 : 16);
        if (at + sz > one) break;
        b.clear();
        for (uint32_t k = 0; k < many; k++) b.insert(b.end(), d.begin() + 24 + k * one + at, d.begin() + 24 + k * one + at + sz);
#ifdef GL_PHONE
        if (f == 5) glTexImage3D(GL_TEXTURE_2D_ARRAY, lv, GL_RGBA8, w, h, many, 0, GL_RGBA, GL_UNSIGNED_BYTE, b.data()); else
#endif
        pCompressedTexImage3D(GL_TEXTURE_2D_ARRAY, lv, blocks(f), w, h, many, 0, (int)b.size(), b.data());
        at += sz; w = std::max(1u, w / 2); h = std::max(1u, h / 2);
    }
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, std::max(0, lv - 1));
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, lv > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
#ifdef GL_PHONE
    if (f == 4 && !readable(id, many, lv - 1)) {                  // then the same without compression
        std::string q = "flat" + n.substr(n.find('/'));
        if (pak->has(q)) { glDeleteTextures(1, &id); plain = true; return stack(q); }
    }
#endif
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
static std::vector<std::string> cells(const char *l) { std::vector<std::string> o(1); for (; *l; l++) if (*l == '\t') o.emplace_back(); else o.back() += *l; return o; }
static void each(const std::string &s, const std::function<void(const char *)> &f) {
    for (size_t i = 0; i < s.size(); ) {
        size_t e = s.find('\n', i);
        if (e == std::string::npos) e = s.size();
        f(s.substr(i, e - i).c_str());
        i = e + 1;
    }
}
bool Render::init(Pak &pk, SceneMaker &maker, std::string &err, const std::function<void(float)> &progress) {
    crew.start();
    pak = &pk;
    glGenTextures(1, &shadowTex);
    glBindTexture(GL_TEXTURE_2D, shadowTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, shadowMade = shadowSize, shadowSize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    auto lamp = [] {                                              // what lies outside is lit
        const float far_[4] = {1, 1, 1, 1};
#ifdef GL_PHONE                                                // not every phone knows borders: the edge of the shadow picture stays empty instead
        (void)far_; glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
#else
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER); glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, far_);
#endif
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    };
    lamp();
    pGenFramebuffers(1, &shadowFbo);
    pBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
    pFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex, 0);
    glDrawBuffer(GL_NONE); glReadBuffer(GL_NONE);
    shadowOn = shadowCan = pCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    pBindFramebuffer(GL_FRAMEBUFFER, glScreen);
    glGenTextures(1, &noShade); glBindTexture(GL_TEXTURE_2D, noShade);       // for pictures without shadows
    const uint32_t lit = 0xFFFFFFFF;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, 1, 1, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, &lit);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    lamp();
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
    bool right = false;
    std::vector<float> lasts;
    each(pak->text("models.tsv"), [&](const char *l) {            // all models there are: how long each lasts when it is shown once, and its box
        if (!right) { right = !strcmp(l, "MDL9"); return; }
        char n[128];
        float t;
        Model m;
        if (sscanf(l, "%127[^\t]\t%f\t%f\t%f\t%f\t%f\t%f\t%f", n, &t, m.lo, m.lo + 1, m.lo + 2, m.hi, m.hi + 1, m.hi + 2) != 8 || !pak->has(n)) return;
        modelId[n] = (int)models.size(); modelName.push_back(n); lasts.push_back(t);
        models.push_back(std::move(m));
    });
    auto lines = [&](const char *file, const std::function<void(const char *)> &f) { each(pak->text(file), f); };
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
    lines("named.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 2) more(f[0], f[1], (float)atof(f[2].c_str())); });
    lines("deaths.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 4) more(f[3], f[3], (float)atof(f[4].c_str())); });
    lines("links.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 7) more(f[6] + "@" + f[7], f[6], (float)atof(f[7].c_str())); });
    lines("beams.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 3) more(f[2], f[2], (float)atof(f[3].c_str())); });
    lines("fx.tsv", [&](const char *l) { auto f = cells(l); if (f.size() > 6) { more(f[2] + "@" + f[5], f[2], (float)atof(f[5].c_str())); more(f[4] + "@" + f[6], f[4], (float)atof(f[6].c_str())); } });
    for (auto &l : looks) {                                       // how long each one lasts when it is shown once
        maker.length.push_back(lasts[l.model]);
    }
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
    if (looks.empty()) return true;                                // an old pack: the caller says so
    kinds.assign(std::begin(USUAL), std::end(USUAL));
    kindsAll = kinds.size();
    std::vector<std::string> all;
    uint64_t last = 0;                                            // what the first picture needs ends with the decorations and the interface
    for (auto &e : pk.f) if (e.first[0] != 'a' && e.first[0] != 'f' && e.first.find(".tsv") == std::string::npos) all.push_back(e.first);
    each(pak->text("props.tsv"), [&](const char *l) { auto i = pk.f.find(std::string(l, strcspn(l, "\t"))); if (i != pk.f.end()) last = std::max(last, i->second.at); });
    for (auto &n : all) { if (n[0] == 'i') last = std::max(last, pk.f[n].at); }
    for (auto &n : all) first += pk.f[n].at <= last;
    pk.ahead(all);
    while (!later && !whole()) { if (!load(50, err)) return false; if (progress) progress(loaded()); }
    return true;
}
void Render::scenery() {
    each(pak->text("props.tsv"), [&](const char *l) {
        char m[128];
        Prop p;
        if (sscanf(l, "%127[^\t]\t%f\t%f\t%f\t%f\t%f\t%d", m, &p.x, &p.y, &p.z, &p.turn, &p.scale, &p.fixed) != 7 || (p.model = model(m)) < 0) return;
        if (!p.fixed) p.z = height(p.x, p.y);
        props.push_back(p);
    });
}
void Render::arrive(const std::string &n) {
    const double t = nowMs();
    if (n[0] == 'm') { int k = model(n); if (k >= 0) fill(k, n); else pak->get(n); }
    else if (n[0] == 't' || n[0] == 'i') texture(n);
    else pak->get(n);                                             // nobody asked for it
    sendMs += nowMs() - t;
}
bool Render::load(double ms, std::string &err) {
    const double t0 = nowMs();
    std::string n;
    do {
        const double t = nowMs();
        struct Core { unsigned *p; const char *v, *f; };
        const Core core[] = {{&progU, VS_U, FS_U}, {&progT, VS_T, FS_T}, {&progC, VS_T, FS_C}, {&progW, VS_W, FS_W}, {&progL, VS_W, FS_L}, {&progB, VS_B, FS_B}, {&progP, VS_B, FS_P}};
        if (stage < 7) {
            if (!(*core[stage].p = glProgram(core[stage].v, core[stage].f, err))) return false;
            if (!stage++) pUniformBlockBinding(progU, pGetUniformBlockIndex(progU, "Bones"), 0);
            coreMs += nowMs() - t;
        }
        else if (stage == 7) { if (!terrain(err)) return false; scenery(); sendMs += nowMs() - t; stage++; }
        else if (pak->next(n)) arrive(n);
        else if (!kinds.empty()) { uint32_t k = kinds.back(); kinds.pop_back(); if (k & paint::NONE) castProg[k & 3] = shop.cast(k & 1, k & 2); else if (k & paint::DUST) shop.dust(k); else shop.unit(k); }
        else {
            if (stage == 8 && pak->passed() >= first) {            // every model now gets its programs, and the ground its pictures
                stage++; ready = true;
                for (auto &p : props) if (!models[p.model].here) fill(p.model, modelName[p.model]);
                for (auto &m : models) {
                    for (auto &p : m.parts) p.prog = shop.find(p.key);
                    for (auto &d : m.dust) d.skin.prog = shop.find(d.skin.key);
                    for (auto &r : m.ribs) r.skin.prog = shop.find(r.skin.key);
                    for (auto &s : m.splats) s.skin.prog = shop.find(s.skin.key);
                }
                lay();
                return true;
            }
            if (!pak->left() && stage == 9) { stage++; return true; }
            if (stage == 9 && pak->playing) return true;           // the next picture will see
            pak->next(n, 5) ? arrive(n) : void();
        }
    } while (nowMs() - t0 < ms);
    return true;
}
std::string Render::trial() {                                     // makes every program of the start without a pack: a check for a graphics driver not seen before
    std::string o, err;
    struct Core { const char *v, *f; };
    const Core core[] = {{VS_U, FS_U}, {VS_T, FS_T}, {VS_T, FS_C}, {VS_W, FS_W}, {VS_W, FS_L}, {VS_B, FS_B}, {VS_B, FS_P}};
    int bad = 0, n = 0;
    for (auto &c : core) { n++; err.clear(); if (!glProgram(c.v, c.f, err) && !bad++) o = err; }      // left as they are: it is only a check
    for (uint32_t k : USUAL) { n++; if (k & paint::NONE) shop.cast(k & 1, k & 2); else if (k & paint::DUST) shop.dust(k); else shop.unit(k); }
    if (shop.failed && o.empty()) o = shop.first;
    return std::to_string(n) + " programs, " + std::to_string(bad + shop.failed) + " failed in " + std::to_string((int)shop.ms) + " ms" + (o.empty() ? "" : ", the first: " + o);
}
float Render::loaded() const { return stage > 8 ? 1 : (stage + (kindsAll - kinds.size()) * .5f + std::min(pak->passed(), first) * 30.f / std::max<size_t>(1, first)) / (9 + kindsAll * .5f + 30); }
std::string Render::story() const {
    char t[500];
    snprintf(t, sizeof t, "%d models, %d not readable, %zu pictures; main programs %.0f ms, %zu others %.0f ms, %d failed%s%s; card %.0f ms for %.0f MB, unpacking %.0f ms, %.0f ms waited for it, handing over %.0f ms; %d models needed early, %.0f ms, %d entries read alone", (int)models.size(), broken, tex.size(), coreMs, shop.made.size() - 1, shop.ms, shop.failed, shop.failed ? ": " : "", shop.first.substr(0, 120).c_str(),
        pak->card, pak->got / 1e6, pak->unpack, pak->late, sendMs, sudden, suddenMs, pak->alone);
    if (plain) return std::string(t) + "; ground without compression";
    return t;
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
void Render::pose(const Model &m, const Seq *s, float ms, float *out, std::vector<float> &world, float reach, float *grow) const {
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
        if (grow) for (int r = 0; r < 3; r++) { V4 q2 = k[r] * k[r]; *grow = std::max(*grow, q2[0] + q2[1] + q2[2]); }
        k[3] += o[3];
        V4 ab = PICK4(k[0], k[1], 0, 4, 1, 5), cd = PICK4(k[2], k[3], 0, 4, 1, 5), ef = PICK4(k[0], k[1], 2, 6, 3, 7), gh = PICK4(k[2], k[3], 2, 6, 3, 7);
        V4u *e = (V4u *)(out + i * 12);                          // turned on its side: one row for each of x, y, z
        e[0] = PICK4(ab, cd, 0, 1, 4, 5); e[1] = PICK4(ab, cd, 2, 3, 6, 7); e[2] = PICK4(ef, gh, 0, 1, 4, 5);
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
static float swing(float a, float b, float u) { float d = fmodf(b - a + 540, 360) - 180; return a + d * u; }
void Render::frame(const Scene &was, const Scene &is, float mixU, const Camera &c, int w, int h2) {
    W = std::max(1, w); H = std::max(1, h2);
    struct Sum { double &to, t; ~Sum() { to += nowMs() - t; } } sum{spent[7], nowMs()};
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
    drawn = triangles = cast = 0;
    meter.start();
    auto fresh_ = [&] {                                           // the first thing done to the window: waits until the chip and the screen have given it back
        double t = nowMs();
        glClearColor(0, 0, 0, 1);
        glDepthMask(GL_TRUE);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        spent[4] += nowMs() - t;
    };
    if (!is.world) { Small::Use low(small, W, H); fresh_(); return; }
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    // ---- units: gather, pose, upload all bones at once, then draw
    struct Draw { const Model *m; float x, y, z, sc, co, si, h; int team; uint32_t rgb; size_t at; int seq; float ms; float hue[4]; float grow; size_t unit; int own, level, cast; };       // own: numbers of surfaces that change with the animation; level, cast: which of the coarser models, for the picture and for the shadow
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
    if (now < lastT - 5000) clouds.clear();                      // another match has begun: nothing of the last one is left
    lastT = now;
    const float plainHue[4] = {1, 1, 1, 1};
    // want: name of the animation, variant: which of several, key: whose particles these are (0 = none)
    auto plan = [&](int mi, float x, float y, float z, float scale, float face, int team, const char *wn, int variant, float ms, bool loop, bool shared, int64_t key, const float *hue, uint32_t rgb, const float *aim = nullptr) -> int {
        float reach = -1, tilt = 0;
        if (aim) { float dx = aim[0] - x, dy = aim[1] - y, dz = aim[2] - z, flat = hypotf(dx, dy); reach = hypotf(flat, dz) / std::max(.01f, scale); tilt = atan2f(dz, flat); face = atan2f(dy, dx) / R; }
        float sx, sy2;
        Model &m = models[mi];
        float wide = std::max(m.hi[0] - m.lo[0], m.hi[1] - m.lo[1]) * scale * pxPerUnit + 20 + (aim ? reach * scale * pxPerUnit : 0);
        for (auto &s : m.splats) wide = std::max(wide, std::max(fabsf(s.box[1] - s.box[0]), fabsf(s.box[3] - s.box[2])) * scale * pxPerUnit);
        if (!project(x, y, z, sx, sy2) || sx < -wide || sx > W + wide || sy2 < -wide || sy2 > H + wide + m.hi[2] * scale * pxPerUnit) return -1;
        if (!m.here) { double t = nowMs(); fill(mi, modelName[mi]); sudden++; suddenMs += nowMs() - t; }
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
        o.grow = 0;
        pose(*o.m, o.q, o.ms, mat, world, o.reach, &o.grow);
        o.grow = sqrtf(o.grow);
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
        if (!m.parts.empty()) { dr.push_back({&m, x, y, z, scale, co, si, 0, team, rgb, at, seq, ms, {hue[0], hue[1], hue[2], hue[3]}, aim ? 1e9f : (o.same >= 0 ? *jobs[o.same] : o).grow, 0, -1, 0, 0}); }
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
            if (!q.unit) for (auto &o : was.things) if (o.id == q.id) { x = o.x + (x - o.x) * mixU; y = o.y + (y - o.y) * mixU; h3 = o.h + (h3 - o.h) * mixU; break; }      // from a missile: moves with it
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
    const float reach4 = .75f / shadowSize, soft4[4] = {reach4, -reach4, 0, 0}, half[16] = {.5f, 0, 0, 0, 0, .5f, 0, 0, 0, 0, .5f, 0, .5f, .5f, .5f, 1};
    float shadowAt[16];
    mul(half, svp, shadowAt);
    auto daylight = [&](unsigned pr, const float *tone) {
        pUniformMatrix4fv(where(pr, "svp"), 1, GL_FALSE, shadowAt);
        pUniform3fv(where(pr, "lamp"), 8, light.v);
        pUniform4fv(where(pr, "tone"), 1, tone);
        pUniform1i(where(pr, "shade"), 10);
        pUniform4fv(where(pr, "soft"), 1, soft4);
    };
    // ---- what the chip is told about all things, handed over in one go
    auto room = [&](size_t n) { size_t at = (bones.size() + uboAlign - 1) / uboAlign * uboAlign; bones.resize(at + n); return at; };
    static std::vector<int> own;
    size_t sky = 0;
    auto slid = [&](const Draw &d, const Part &p, size_t pi, float lay[5][14], float &share) {       // lights up, fades or slides with the animation
        memcpy(lay, p.lay, sizeof p.lay); share = p.share;
        if (p.moves) for (auto &q : d.m->slides) if (q.part == (int)pi && q.seq == d.seq) {
            if (q.which == 16) share = q.k.at(d.ms);
            else if (q.which < 5) lay[q.which][3] = q.k.at(d.ms);
            else if (q.which >= 8 && q.which < 13) { lay[q.which - 8][6] = q.k.at(d.ms, 2, 0); lay[q.which - 8][7] = q.k.at(d.ms, 2, 1); }
            else if (q.which >= 24 && q.which < 29) lay[q.which - 24][9] = q.k.at(d.ms);
            else if (q.which >= 32 && q.which < 37) lay[q.which - 32][8] = q.k.at(d.ms);
            else if (q.which >= 40 && q.which < 45) { lay[q.which - 40][4] = q.k.at(d.ms, 2, 0); lay[q.which - 40][5] = q.k.at(d.ms, 2, 1); }
        }
    };
    if (!dr.empty()) {
        own.clear();
        const float texel = 2 * std::min(60.f, c.dist * .62f) / shadowSize;
        for (auto &d : dr) {
            paint::Unit q{{d.x, d.y, d.z, d.sc}, {d.co, d.si, d.h, 0}, {team[d.team & 15][0], team[d.team & 15][1], team[d.team & 15][2], 1}, {d.hue[0], d.hue[1], d.hue[2], d.hue[3]}};
            if (d.rgb) for (int k = 0; k < 3; k++) q.team[k] = (d.rgb >> (16 - k * 8) & 255) / 255.f;
            memcpy(&bones[d.unit = room(sizeof q)], &q, sizeof q);
            float far_ = std::max(1.f, (d.x - eye[0]) * f[0] + (d.y - eye[1]) * f[1] + (d.z - eye[2]) * f[2]), big = std::max(1e-6f, fabsf(d.sc) * d.grow), off = coarse * far_ / (pxPerUnit * c.dist * big);
            for (auto &l : d.m->levels) { if (l.error <= off) d.level++; if (l.error <= std::max(off, 1.5f * texel / big)) d.cast++; }
            for (size_t pi = 0; pi < d.m->parts.size(); pi++) if (d.m->parts[pi].moves) {
                float lay[5][14], share;
                paint::Stuff o;
                slid(d, d.m->parts[pi], pi, lay, share);
                stuff(d.m->parts[pi], lay, share, o);
                if (d.own < 0) { d.own = (int)own.size(); own.resize(own.size() + d.m->parts.size(), -1); }
                memcpy(&bones[own[d.own + pi] = (int)room(sizeof o)], &o, sizeof o);
            }
        }
        paint::Frame q = {};
        memcpy(q.vp, vp, 64); memcpy(q.svp, shadowAt, 64); memcpy(q.eye, eye, 12); memcpy(q.tone, light.tone, 16); memcpy(q.soft, soft4, 16);
        for (int k = 0; k < 24; k++) q.lamp[k / 3][k % 3] = light.v[k];
        memcpy(&bones[sky = room(sizeof q)], &q, sizeof q);
        bones.resize(bones.size() + 768 * 16);                    // the last model may read past its own bones
        pBindBuffer(GL_UNIFORM_BUFFER, ubo);
        pBufferData(GL_UNIFORM_BUFFER, bones.size(), bones.data(), GL_STREAM_DRAW);
    }
    struct Item { uint64_t order; const Draw *d; int part; };
    static std::vector<Item> items;
    struct { int prog; const Model *m; size_t unit, at; const Model *stuff; int part, own; unsigned t[7]; int cull; const Draw *d; } now_;       // what the chip is set to
    auto forget = [&] { now_ = {-2, nullptr, ~(size_t)0, ~(size_t)0, nullptr, -1, -1, {}, -1, nullptr}; };
    auto pick_ = [&](int i, unsigned t) { if (now_.t[i] == t) return; now_.t[i] = t; pActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, t); };
    auto body = [&](const Draw &d) {                             // its corners, bones and place
        if (now_.m != d.m) { now_.m = d.m; pBindVertexArray(d.m->vao); }
        if (now_.at != d.at) { now_.at = d.at; pBindBufferRange(GL_UNIFORM_BUFFER, 0, ubo, d.at, 768 * 16); }
        if (now_.unit != d.unit) { now_.unit = d.unit; pBindBufferRange(GL_UNIFORM_BUFFER, 2, ubo, d.unit, sizeof(paint::Unit)); }
    };
    auto made = [&](const Draw &d, int pi, bool still) {          // what a surface is made of
        const int o = still || d.own < 0 ? -1 : own[d.own + pi];
        if (o >= 0 ? now_.own == o : now_.own < 0 && now_.stuff == d.m && now_.part == pi) return;
        now_.own = o; now_.stuff = d.m; now_.part = pi;
        if (o >= 0) pBindBufferRange(GL_UNIFORM_BUFFER, 3, ubo, o, sizeof(paint::Stuff));
        else pBindBufferRange(GL_UNIFORM_BUFFER, 3, d.m->vb, d.m->stuff + pi * stuffStep(), sizeof(paint::Stuff));
    };
    auto corners = [&](const Draw &d, int pi, int level) {
        const Part &p = d.m->parts[pi];
        const uint32_t first = level ? d.m->levels[level - 1].at[pi * 2] : p.first, count = level ? d.m->levels[level - 1].at[pi * 2 + 1] : p.count;
        if (count) glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, (void *)(size_t)(first * 2));
        return (int)count / 3;
    };
    auto inOrder = [] { std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.order < b.order; }); };
    forget();
    if (sky) pBindBufferRange(GL_UNIFORM_BUFFER, 1, ubo, sky, sizeof(paint::Frame));
    pActiveTexture(GL_TEXTURE10); glBindTexture(GL_TEXTURE_2D, shadowOn ? shadowTex : noShade); pActiveTexture(GL_TEXTURE0);
    if (shadowOn) {
        if (shadowMade != shadowSize) { pActiveTexture(GL_TEXTURE10); glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, shadowMade = shadowSize, shadowSize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr); pActiveTexture(GL_TEXTURE0); }
        pBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
        glViewport(0, 0, shadowSize, shadowSize);
        glDepthMask(GL_TRUE); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(2, 4);
#ifdef GL_PHONE
        glEnable(GL_SCISSOR_TEST); glScissor(2, 2, shadowSize - 4, shadowSize - 4);
#endif
        items.clear();
        for (auto &d : dr) if (d.hue[3] >= .5f) for (size_t pi = 0; pi < d.m->parts.size(); pi++) if (d.m->parts[pi].cast >= 0)
            items.push_back({(uint64_t)d.m->parts[pi].cast << 60 | (uint64_t)(d.m - models.data()) << 40 | (uint64_t)pi << 32 | (uint32_t)(&d - dr.data()), &d, (int)pi});
        inOrder();
        for (auto &q : items) {
            const Part &p = q.d->m->parts[q.part];
            const int g = castProg[p.cast];
            if (g < 0) continue;
            if (now_.prog != g) { now_.prog = g; pUseProgram(shop.made[g].id); pUniformMatrix4fv(shop.made[g].loc[paint::L_SUN], 1, GL_FALSE, svp); }
            body(*q.d);
            if (p.cast & 2) { made(*q.d, q.part, true); pick_(4, p.t[p.bits & 64 ? 4 : 0]); }
            cast += corners(*q.d, q.part, q.d->cast);
        }
        pActiveTexture(GL_TEXTURE0);
        glDisable(GL_POLYGON_OFFSET_FILL);
#ifdef GL_PHONE
        glDisable(GL_SCISSOR_TEST);
#endif
    }
    meter.done(Meter::SHADOW);
    glFlush();                                                    // the chip has something to do while this thread waits for the window
    double t4 = nowMs();
    spent[5] += t4 - t1;
    Small::Use low(small, W, H);
    fresh_();
    meter.done(Meter::GAP);
    t1 = nowMs();
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    if (stencil < 0) {                                            // whether units can leave a mark where they are
        int n = 0;
        if (pGetFramebufferAttachmentParameteriv) { pGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_STENCIL, GL_FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE, &n); if (glGetError()) n = 0; }
        stencil = n >= 8;
    }
    const bool early = stencil > 0 && !dr.empty();

    // ---- units
    auto when = [&](const Draw &d, const Part &p) { return p.blend > 1 ? 2 : p.blend == 1 || d.hue[3] < .99f ? 1 : 0; };      // a see-through unit is drawn with the see-through surfaces
    bool told = false;                                            // the program for everything knows about this picture
    auto paintAll = [&](const Draw &d, const Part &p, size_t pi) {      // a surface with the program that can do everything
        if (now_.prog != 0) {
            now_.prog = 0;
            pUseProgram(progU);
            if (!told) {
                told = true;
                pUniformMatrix4fv(where(progU, "vp"), 1, GL_FALSE, vp);
                pUniform3f(where(progU, "eye"), eye[0], eye[1], eye[2]);
                static const char *slot[7] = {"tex", "tn", "ts", "te", "ta", "tb", "tf"};
                for (int i = 0; i < 7; i++) pUniform1i(where(progU, slot[i]), i);
                daylight(progU, light.tone);
            }
        }
        body(d);
        if (now_.d != &d) {                                         // where it stands and its colours
            now_.d = &d;
            pUniform4f(where(progU, "at"), d.x, d.y, d.z, d.sc); pUniform4f(where(progU, "turn"), d.co, d.si, d.h, 0);
            const float *k = team[d.team & 15];
            float own[3] = {(d.rgb >> 16 & 255) / 255.f, (d.rgb >> 8 & 255) / 255.f, (d.rgb & 255) / 255.f};
            if (d.rgb) k = own;
            pUniform4f(where(progU, "team"), k[0], k[1], k[2], 1);
            pUniform4fv(where(progU, "hue"), 1, d.hue);
        }
        float nu[8] = {p.num[0], p.num[1], p.share, 0, 1, 1, 0, 0}, lay[5][14];
        slid(d, p, pi, lay, nu[2]);
        float tu[20], mo[20], la5[20], ri[20];
        for (int i = 0; i < 5; i++) {                           // tiles and turn about the middle of the picture
            const float *l = lay[i], co = l[8] ? cosf(l[8]) : 1, si = l[8] ? sinf(l[8]) : 0, half = l[8] ? .5f : 0;
            float t[4] = {co * l[4], -si * l[5], si * l[4], co * l[5]}, m2[4] = {l[6] + half - half * (co - si), l[7] + half - half * (si + co), l[2], l[9]}, y[4] = {l[0], l[1], l[3], p.big[i]};
            memcpy(tu + i * 4, t, 16); memcpy(mo + i * 4, m2, 16); memcpy(la5 + i * 4, y, 16); memcpy(ri + i * 4, l + 10, 16);
        }
        pUniform4fv(where(progU, "turns"), 5, tu); pUniform4fv(where(progU, "move"), 5, mo); pUniform4fv(where(progU, "lay"), 5, la5); pUniform4fv(where(progU, "num"), 2, nu);
        pUniform4fv(where(progU, "rim"), 5, ri);
        pUniform3i(where(progU, "kind"), (int)p.blend, (int)p.bits, (int)p.num[2] | (int)p.num[3] << 8);
        for (int i = 0; i < 7; i++) if (!i || (p.bits & 4u << i)) pick_(i, p.t[i]);
    };
    auto put = [&](const Draw &d, int pi) {
        const Part &p = d.m->parts[pi];
        const int cull = !p.both && !p.blend && d.hue[3] >= .99f && d.sc > 0;      // the far side of a shell of light shines through
        if (cull != now_.cull) { now_.cull = cull; if (cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); }
        if (p.prog < 1) paintAll(d, p, pi);
        else {
            const paint::Program &g = shop.made[p.prog];
            if (now_.prog != p.prog) { now_.prog = p.prog; pUseProgram(g.id); }
            body(d); made(d, pi, false);
            static const uint32_t needs[7] = {~0u, paint::NORMAL, paint::SPEC, paint::GLOW, paint::MASK, paint::MASK2, paint::GLOW2};
            for (int i = 0; i < 7; i++) if (g.key & needs[i]) pick_(i, p.t[i]);
        }
        triangles += corners(d, pi, d.level);
    };
    auto solid = [&] {
        forget();
        if (early) { glEnable(GL_STENCIL_TEST); glStencilFunc(GL_ALWAYS, 1, 255); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); }
        items.clear();
        for (auto &d : dr) {
            if (d.hue[3] < .99f) continue;
            bool any = false;
            for (size_t pi = 0; pi < d.m->parts.size(); pi++) {
                auto &p = d.m->parts[pi];
                if (p.blend) continue;
                any = true;
                items.push_back({(uint64_t)p.again << 63 | (uint64_t)((p.bits & 512) != 0) << 62 | (uint64_t)(p.prog + 1) << 52 | (uint64_t)(d.m - models.data()) << 36 | (uint64_t)pi << 28 | (uint32_t)(&d - dr.data()), &d, (int)pi});
            }
            drawn += any;
        }
        inOrder();
        for (auto &q : items) put(*q.d, q.part);
        glDisable(GL_CULL_FACE); pActiveTexture(GL_TEXTURE0);
        if (early) glStencilFunc(GL_ALWAYS, 0, 255);              // the ground takes the mark away where it is in front
        double t = nowMs();
        spent[3] += t - t1; t1 = t;
        meter.done(Meter::SOLID);
    };
    if (early) solid();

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
    float day[3];
    for (int k = 0; k < 3; k++) day[k] = light.v[k] + light.v[6 + k] * .62f + light.v[12 + k] * .35f + light.v[18 + k] * .25f;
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
    if (early) { glStencilFunc(GL_EQUAL, 0, 255); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP); }
    meter.done(Meter::GROUND);
    static int phase = 0;
    const float *film = nullptr;
    int brush = -1;                                               // program for particles in use: 0 the one for everything
    const Skin *worn = nullptr;
    uint32_t worn2 = 0;
    auto soft = [&](const float *tone) {                          // ready to draw particles or ground pictures
        film = tone; phase++; brush = -1; worn = nullptr;
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glDepthMask(GL_FALSE);
    };
    auto wear = [&](const Skin &q, uint32_t who) {
        if (&q == worn && who == worn2) return;
        worn = &q; worn2 = who;
        if (q.blend == 4) glBlendFunc(GL_ZERO, GL_SRC_COLOR); else if (q.blend == 5) glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR); else glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        const float own[3] = {(who >> 16 & 255) / 255.f, (who >> 8 & 255) / 255.f, (who & 255) / 255.f};
        if (q.prog > 0) {
            using namespace paint;
            Program &g = shop.made[q.prog];
            if (brush != q.prog) { brush = q.prog; pUseProgram(g.id); }
            if (g.phase != phase) { g.phase = phase; pUniformMatrix4fv(g.loc[L_VP], 1, GL_FALSE, vp); pUniform3fv(g.loc[L_DAY], 1, day); pUniform4fv(g.loc[L_TONE], 1, film); }
            float pick[16] = {}, amt[16], lim[16], full[4];
            for (int i = 0; i < 4; i++) {
                const int h = (int)q.lay[i * 4 + 2], ch = h & 7;
                const float l = q.lay[i * 4 + 3];
                const bool mask = i == 1 || i == 2;
                pick[i * 4 + (ch == 3 || (mask && (!ch || ch > 5)) ? 0 : ch < 3 ? 3 : ch == 4 ? 1 : 2)] = 1;
                amt[i * 4] = h & 16 ? -l : l; amt[i * 4 + 1] = h & 16 ? l : 0; amt[i * 4 + 2] = h & 512 ? 1.f : 1e9f; amt[i * 4 + 3] = ch > 1;
                for (int a = 0; a < 2; a++) { lim[i * 4 + a] = h & 128 << a ? .004f : -1e9f; lim[i * 4 + 2 + a] = h & 128 << a ? .996f : 1e9f; }
                full[i] = h & 8 ? 1.f : 0.f;
            }
            if (!(q.bits & 16)) amt[12] = amt[13] = 0;
            const int h3 = (int)q.lay[14], way = q.bits & 16 ? h3 >> 5 & 3 : 0;
            pUniform4fv(g.loc[L_LAY], 4, q.lay); pUniform4fv(g.loc[L_FULL], 1, full); pUniform4fv(g.loc[L_PICK], 4, pick); pUniform4fv(g.loc[L_AMT], 4, amt);
            pUniform4f(g.loc[L_HOW], q.bright, (int)q.lay[2] & 1024 ? 1.f : 0.f, q.gain, h3 & 1024 ? 1.f : 0.f);
            pUniform2f(g.loc[L_WAY], way == 1 || way == 2 ? 0.f : 1.f, (float)(way == 3 ? 0 : way));
            pUniform3fv(g.loc[L_TEAM], 1, own);
            if (g.key & D_RARE) { pUniform4fv(g.loc[L_LIM], 4, lim); pUniform4fv(g.loc[L_RIM], 4, q.rim); pUniform1f(g.loc[L_BUMPS], q.bits & 32 ? 1.f : 0.f); pActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, q.tn ? q.tn : white); }
            static const uint32_t needs[4] = {~0u, D_MASK, D_MASK2, D_GLOW};
            for (int i = 3; i >= 0; i--) if (g.key & needs[i]) { pActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, q.t[i]); }
            return;
        }
        if (brush != 0) {
            brush = 0;
            pUseProgram(progP);
            pUniformMatrix4fv(where(progP, "vp"), 1, GL_FALSE, vp);
            pUniform1i(where(progP, "tex"), 0); pUniform1i(where(progP, "ta"), 1); pUniform1i(where(progP, "tb"), 2); pUniform1i(where(progP, "te"), 3); pUniform1i(where(progP, "tn"), 4);
            pUniform3f(where(progP, "day"), day[0], day[1], day[2]); pUniform4fv(where(progP, "tone"), 1, film);
        }
        pUniform3i(where(progP, "kind"), (int)q.blend, (int)(q.bits & 255), 0); pUniform2f(where(progP, "bright"), q.bright, q.gain); pUniform4fv(where(progP, "lay"), 4, q.lay); pUniform3fv(where(progP, "team"), 1, own);
        for (int i = 3; i >= 0; i--) if (!i || (i == 1 && q.bits & 2) || (i == 2 && q.bits & 8) || (i == 3 && q.bits & 16)) { pActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, q.t[i]); }
        if (q.bits & 32) { pUniform4fv(where(progP, "rim"), 4, q.rim); pActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, q.tn); }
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
        pActiveTexture(GL_TEXTURE0);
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

    if (early) glDisable(GL_STENCIL_TEST);
    meter.done(Meter::MARKS);
    { double t = nowMs(); spent[2] += t - t1; t1 = t; }
    if (!dr.empty()) {
        if (!early) solid();
        for (int pass = 1; pass < 3; pass++) {                     // see-through ones, glowing ones on top: these in their order
            if (pass == 1) { flood(); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
            else { glBlendFunc(GL_ONE, GL_ONE); glDepthMask(GL_FALSE); }
            forget();
            bool free_ = pass == 2;                                // light that is only added may come in any order
            items.clear();
            for (auto &d : dr) {
                if (d.hue[3] < .01f) continue;
                for (size_t pi = 0; pi < d.m->parts.size(); pi++) {
                    auto &p = d.m->parts[pi];
                    if (when(d, p) != pass) continue;
                    free_ = free_ && p.blend < 4;
                    items.push_back({(uint64_t)(p.prog + 1) << 52 | (uint64_t)(d.m - models.data()) << 36 | (uint64_t)pi << 28 | (uint32_t)(&d - dr.data()), &d, (int)pi});
                }
            }
            if (free_) inOrder();
            int way = 0;                                           // how the last one was mixed in
            for (auto &q : items) {
                auto &p = q.d->m->parts[q.part];
                int w2 = p.blend == 4 || p.blend == 5 ? p.blend : 0;
                if (pass == 2 && w2 != way) { way = w2; if (way == 4) glBlendFunc(GL_ZERO, GL_SRC_COLOR); else if (way == 5) glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR); else glBlendFunc(GL_ONE, GL_ONE); }
                put(*q.d, q.part);
            }
            glDisable(GL_CULL_FACE); pActiveTexture(GL_TEXTURE0);
        }
        glDepthMask(GL_TRUE); glDisable(GL_BLEND);
    }
    meter.done(Meter::SEE);
    // ---- particles: drawn back to front
    {
        double t3 = nowMs();
        crew.wait();
        spent[1] += nowMs() - t3; spent[3] += t3 - t1; t1 = nowMs();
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
            pActiveTexture(GL_TEXTURE0);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_TRUE); glDisable(GL_BLEND);
        }
        meter.done(Meter::DUST);
        spent[6] += nowMs() - t1;
    }
    pUseProgram(progB);
    pBindVertexArray(bVao);
    quads(false);
    pBindVertexArray(0);
}
