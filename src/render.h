// Draws the world from the local pack that tools/pack.py makes out of the user's own install.
#pragma once
#include "gl.h"
#include "pak.h"
#include "small.h"
#include "scene.h"
#include "crew.h"
#include "meter.h"
#include "paint.h"

struct Camera { float x = 84, y = 124, dist = 34, pitch = 56, yaw = 90, fov = 27.8f, lift = 0; };

class Render {
public:
    bool init(Pak &pak, SceneMaker &maker, std::string &err, const std::function<void(float)> &progress = nullptr);
    bool later = false;                                                       // init only finds out what there is; load() does the work bit by bit
    bool load(double ms, std::string &err);                                   // goes on for so long; false: it cannot
    float loaded() const;                                                     // how much of what the first picture needs is there
    bool whole() const { return stage > 9; }                                   // everything is there
    const std::map<uint32_t, int> &asked() const { return wanted; }            // kinds of surfaces and how many there are of each
    std::string story() const;                                                // what loading was busy with, for the log
    std::string trial();                                                      // makes all programs of the start, for a check; needs no pack
    void frame(const Scene &was, const Scene &is, float u, const Camera &c, int w, int h);   // u: how far from the older to the newer scene
    bool project(float x, float y, float z, float &sx, float &sy) const;      // to pixels of the last frame
    bool ground(float sx, float sy, float &x, float &y) const;                // the floor under a pixel
    int pick(float sx, float sy, float slack = 0) const;                                       // the unit under a pixel
    bool anchor(int unit, float &sx, float &sy, float *halfHeight = nullptr) const;       // the middle of a unit, in pixels
    float height(float x, float y) const;
    unsigned texture(const std::string &n, int *w = nullptr, int *h = nullptr);
    const std::vector<SUnit> &units() const { return shown; }
    float bodyHeight(const SUnit &u) const;
    void box(int look, float *lo, float *hi) const { const Look &l = looks[look]; for (int i = 0; i < 3; i++) { lo[i] = models[l.model].lo[i] * l.scale; hi[i] = models[l.model].hi[i] * l.scale; } }
    float perUnit() const { return pxPerUnit; }                               // pixels per world unit at the point looked at
    int drawn = 0, triangles = 0, specks = 0, cast = 0;
    int shadowSize = 2048;
    float coarse = 1;                                                         // how far, in pixels, a model with fewer triangles may be off
    bool fine = true;                                                         // bumps and gloss of the ground
    Small small;
    Meter meter;
    Crew crew;                                                                  // the second core for bones and particles
    double spent[8] = {};                                                       // ms since the log asked last: bones, waiting for particles, drawing the ground, drawing units, waiting for the window, shadows, drawing particles, all of frame()
    int dustMost = 5000;                                                        // beyond that many particles new ones come one at a time
    int step = 0;                                                               // how much easier than the standard best picture it is made for the graphics chip; below 0 finer still
    static const int STEPS = 8, FINEST = -2;
    int best = 0;                                                               // the finest step the chosen picture quality allows
    float dustTimes = 1;                                                        // the chosen amount of effects
    const char *choose(int picture, int effects) {                              // the player's choice: 0 smooth .. 3 finest; 0 few .. 2 many effects
        static const int top[4] = {3, 0, -1, -2};
        static const float dust[3] = {.5f, 1, 2.5f};
        best = top[picture < 0 ? 0 : picture > 3 ? 3 : picture];
        dustTimes = dust[effects < 0 ? 0 : effects > 2 ? 2 : effects];
        return ease(best);
    }
    const char *ease(int n) {                                                   // what is hardly seen goes first
        static const struct { float coarse; int shadow, dust; float scale; bool fine, shade; const char *name; } k[STEPS + 1 - FINEST] = {
            {.5f, 4096, 8000, 1, true, true, "the finest models and shadows"}, {.7f, 4096, 6000, 1, true, true, "finer models and shadows"},
            {1, 2048, 5000, 1, true, true, "everything"}, {1.7f, 2048, 5000, 1, true, true, "simpler models"}, {2.2f, 1024, 5000, 1, true, true, "shadows at half size"}, {2.5f, 1024, 2500, 1, true, true, "fewer particles"},
            {2.5f, 1024, 2500, .85f, true, true, "the world at 85% of the size"}, {2.5f, 1024, 2000, .85f, false, true, "simple ground"}, {2.5f, 1024, 2000, .7f, false, true, "the world at 70% of the size"},
            {3, 1024, 1500, .7f, false, false, "simple shadows"}, {3, 1024, 1500, .5f, false, false, "the world at half size"}};
        step = n < best ? best : n > STEPS ? STEPS : n;
        auto &q = k[step - FINEST];
        coarse = q.coarse; shadowSize = q.shadow; dustMost = (int)(q.dust * dustTimes); small.scale = q.scale; fine = q.fine; shadowOn = q.shade && shadowCan;
        return q.name;
    }

private:
    struct Part { uint32_t first, count, blend, bits; float share, num[4], lay[5][14], big[5]; unsigned t[7]; bool moves = false, both = false, again = false; uint32_t key = 0; int prog = -1, cast = -1; };   // num: shine, its strength, cut, its channel. Layers: colour, glow, transparency, second glow, second transparency; each channel, way, uv set, strength, tiles, offset, turn, plus, rim (kind, power, low, high). Textures: colour, normal, specular, glow, transparency twice, second glow
    struct Light { float v[24], tone[4], ground[4], gloss[2]; };
    struct Bone { int parent; float rest[10], inv[12]; };
    struct Track { int bone, ch, n; const float *t, *k; };
    struct Seq { std::string name; float len; std::vector<Track> tr; };
    struct Keys { int n = 0; const float *t = nullptr, *v = nullptr; float at(float ms, int w = 1, int k = 0) const; };
    struct Skin { uint32_t blend, bits; float bright, gain, lay[16]; unsigned t[4], tn = 0; float rim[16]; uint32_t key = 0; int prog = -1; };     // what particles and ground pictures are made of
    struct Dust { int bone; uint32_t flags, type, area, emit, most; int cols, rows; uint32_t frames, rand; Skin skin; uint32_t col[6]; float n[45]; std::vector<Keys> rate, burst; };
    struct Rib { int bone; uint32_t type, cull, flags, on; Skin skin; uint32_t col[3]; float n[15]; std::vector<Keys> k; };      // k: seven per animation - on, length, speed, width, three colours
    struct Slide { int part, which, seq; Keys k; };
    struct Level { float error; std::vector<uint32_t> at; };                  // fewer triangles: how far off they are in the units of the model; first and count for each part
    struct Splat { float box[4]; Skin skin; };
    struct Model { std::vector<Dust> dust; std::vector<Rib> ribs; int end = -1; bool here = false; std::vector<Slide> slides; std::vector<Splat> splats; std::map<std::string, int> place;
                   std::vector<uint8_t> raw; unsigned vao = 0, vb = 0, ib = 0; float lo[3], hi[3]; std::vector<Part> parts; std::vector<Bone> bones; std::vector<Seq> seq; size_t stuff = 0; std::vector<Level> levels; int corners = 0; };
    struct Look { int model; float scale, height; };
    struct Prop { int model; float x, y, z, turn, scale; int fixed; };
    struct Tex { unsigned id; int w, h; };
    struct Speck { float x, y, z, vx, vy, vz, age, life, ks, kr, kc; int frame; };
    struct Knot { float x, y, z, vx, vy, vz, sx, sy, sz, age; };                  // one point of a trail: place, speed, the way it is wide
    struct Trail { std::vector<Knot> k; float since = 0, off = 0; bool on = false; };
    struct Cloud { float ms = 0; std::vector<Trail> t; int model = 0, seq = -1; float last = -1, size = 1; uint32_t seen = 0; std::vector<std::vector<Speck>> s; std::vector<float> owed; float tint[4] = {1, 1, 1, 1}; uint32_t who = 0xffffff; };
    std::unordered_map<int64_t, Cloud> clouds;
    struct Stain { Skin skin; int first, count; uint32_t who = 0xffffff; };
    struct Decal { int model; float x, y, turn, scale, hue[4]; uint32_t who; };      // a ground picture that comes and goes
    std::vector<Decal> decals, laid;
    std::vector<Stain> marks;
    unsigned dVao = 0, dVb = 0;
    void patch(std::vector<float> &v, std::vector<Stain> &to, const Splat &s, float px, float py, float turn, float scale, const float *hue, uint32_t who) const;
    std::vector<Stain> stains;                                                // pictures lying on the ground
    unsigned progP = 0, sVao = 0, sVb = 0, pVao = 0, pVb = 0, lVb = 0;        // lVb: how far above the ground each corner of a particle is
    uint32_t frameNo = 0, dice = 7;
    float lastT = -1;
    float any() { dice = dice * 1664525u + 1013904223u; return (dice >> 8) / 16777216.f; }
    void puff(const Model &m, Cloud &c, int seq, float ms, float len, const float *bones, const float *at, float size, float co, float si, float dt);
    void drag(const Model &m, Cloud &c, int seq, float ms, const float *bones, const float *at, float size, float co, float si, float dt);
    struct Lot { const Skin *skin; int first, count; float far_; uint32_t who; };      // who: the colour of its player
    void strip(const Rib &r, int seq, float ms, float size, const float *tint, const std::vector<Knot> &k, const std::vector<float> &a, std::vector<float> &v) const;
    std::unordered_map<int, std::vector<float>> muzzle;                       // where the weapons of the units in sight are
    void lay();
    Pak *pak = nullptr;
    std::map<std::string, int> modelId;
    std::vector<Model> models;
    std::unordered_map<std::string, Tex> tex;
    std::vector<Look> looks;
    std::vector<Prop> props;                                                  // the map's own decorations
    std::map<std::string, Light> lights;
    std::vector<SUnit> shown;
    std::vector<float> hm;
    int tw = 0, th = 0, W = 1, H = 1;
    float pxPerUnit = 20;
    unsigned shadowTex = 0, shadowFbo = 0, noShade = 0;
    int shadowMade = 0, stencil = -1;
    float svp[16], glide = -1;
    bool shadowOn = true, shadowCan = true;

    unsigned progU = 0, progT = 0, progB = 0, ubo = 0, tVao = 0, mask[2] = {}, bVao = 0, bVb = 0, white = 0;
    struct Patch { int first, count, set; float x, y; };                      // 8 by 8 cells of ground, or the cliffs on them
    std::vector<Patch> patches, cliffs;
    struct Rock { unsigned t[4]; float num[4]; };
    struct Pool { int first, count; bool lava; float col[4], num[4], rim[2]; };
    struct Crust { unsigned t[3]; float n[8]; };                              // a layer of the lava: strength, tiles, its way; glow, how solid, shine, its strength
    struct { float lie[4] = {.125f, .125f, 0, 0}, haze[3] = {}, mist[3] = {}, sky[3] = {}; int floors[64] = {}; unsigned colour = 0, bump = 0, ripple = 0; std::vector<Rock> rock; std::vector<Pool> pools; std::vector<Crust> lava; } land;
    unsigned progC = 0, progW = 0, progL = 0, cVao = 0, wVao = 0, black = 0;
    unsigned stack(const std::string &n);
    bool plain = false;                                                       // the layers of the ground lie there uncompressed
    float vp[16], eye[3], ivp[16];
    int uboAlign = 256;

    paint::Shop shop;
    int castProg[4] = {-1, -1, -1, -1};                                        // shadows: one bone for each corner, with holes
    std::map<uint32_t, int> wanted;                                           // kinds of surfaces and how many there are of each
    void kind(const Model &m, size_t part, const std::vector<char> &slip, const uint8_t *corners, const uint16_t *order);
    void kind(Skin &q);
    void stuff(const Part &p, const float lay[5][14], float share, paint::Stuff &o) const;
    size_t stuffStep() const { return (sizeof(paint::Stuff) + uboAlign - 1) / uboAlign * uboAlign; }
    bool ready = false;                                                       // the programs are there
    int model(const std::string &n) const { auto i = modelId.find(n); return i == modelId.end() ? -1 : i->second; }
    void fill(int model, const std::string &n);
    bool terrain(std::string &err);
    void scenery();
    void arrive(const std::string &n);
    void programs(const std::vector<uint32_t> &keys);
    std::vector<std::string> modelName;
    std::vector<uint32_t> kinds;                                              // programs still to be made
    int stage = 0, broken = 0, sudden = 0;                                    // of loading; models that could not be read; models needed before their turn
    size_t first = 0, kindsAll = 0;                                           // entries the first picture needs
    double coreMs = 0, sendMs = 0, suddenMs = 0;
    void pose(const Model &m, const Seq *s, float ms, float *out, std::vector<float> &world, float reach = -1, float *grow = nullptr) const;
    struct Job { const Model *m; int mi; float x, y, z, scale, face, tilt, reach, ms; int team; bool shared, aim; int64_t key; float hue[4], to[3]; uint32_t rgb; const Seq *q; int seq, same; size_t at; float grow; std::vector<float> world; };   // one model of this picture; same: the job whose bones it wears
    std::vector<std::unique_ptr<Job>> jobs;
    struct Place { unsigned pr; const char *n; int at; };
    Place places[512] = {};
    int where(unsigned pr, const char *n) { Place &p = places[((size_t)n >> 1 ^ (size_t)n >> 9 ^ pr * 37) & 511]; if (p.n != n || p.pr != pr) p = {pr, n, pGetUniformLocation(pr, n)}; return p.at; }
};
