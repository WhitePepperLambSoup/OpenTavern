// Everything the map script talks to: triggers, time, players, text, dialogs, units, data.
#pragma once
#include <algorithm>
#include "galaxy.h"
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <deque>
#include <array>
#include <map>
#include <memory>
#include <set>

struct Xml {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attr;
    std::vector<Xml> kids;
    const std::string *get(const char *k) const { for (auto &a : attr) if (a.first == k) return &a.second; return nullptr; }
};
bool xmlParse(const std::string &s, Xml &root);
extern FILE *(*openData)(const char *path);                       // how the pack, the rules and the trained numbers are opened: an app has them inside its own file

// The game's data tables, merged over all dependencies.
class Catalog {
public:
    struct Entry { std::string cls, id, parent; std::vector<Xml> f; };
    void load(const std::string &dir);
    const Entry *find(const std::string &kind, const std::string &id) const;
    std::string field(const std::string &kind, const std::string &id, const std::string &path) const;   // "" when absent
    int count(const std::string &kind, const std::string &id, const std::string &path) const;
    std::vector<const Xml *> list(const std::string &kind, const std::string &id, const std::string &name) const;   // a whole array field
    std::vector<const Xml *> gather(const std::string &kind, const std::string &id, const std::string &name) const;
    mutable std::unordered_map<std::string, std::pair<bool, std::vector<const Xml *>>> lists;
    mutable std::deque<Xml> blended;                      // entries put together from several layers
    const std::vector<std::string> &ids(const std::string &kind) const;
    size_t size() const;
    mutable std::set<std::string> asked;                                    // kinds looked into, when built with TAVERN_ASKED
    void save(class Out &o, const std::set<std::string> &kinds) const;      // one file instead of 1300 text files
    void open(class In &i);
private:
    std::map<std::string, std::unordered_map<std::string, Entry>> data;     // kind ("Unit") -> id -> entry
    std::map<std::string, std::vector<std::string>> order;
    std::unordered_map<std::string, Entry> defaults;                        // class -> defaults
    mutable std::unordered_map<std::string, std::vector<const Entry *>> bases;
    const std::vector<const Entry *> &basesOf(const std::string &cls) const;
    const Xml *lookup(const Entry *e, const std::string &name, const std::string &index, int depth) const;
    bool every(const Entry *e, const std::string &name, const std::string &index, std::vector<const Xml *> &o, int depth) const;
};

struct Ctx {
    int trig = 0, player = 0, unit = 0, unit2 = 0, control = 0, key = 0, dmgPlayer = 0, order = 0;
    int32_t chat = 0, effect = 0, behavior = 0, amount = 0, attempted = 0;
    bool ctrl = false, alt = false, death = false;
    int how = 0;                                      // kind of death, as c_deathType
};
struct Job { int id = 0, waitFor = 0; gx::Thread t; Ctx c; };
struct Trig { int fn; bool on; };
enum EvKind { E_INIT, E_PERIODIC, E_GENERIC, E_CONTROL, E_CHAT, E_KEY, E_CREATED, E_DIED, E_REMOVED, E_SELECTED, E_BEHAVIOR, E_DAMAGED,
              E_ABILITY, E_ORDER, E_REGION, E_CARGO, E_PROPERTY, E_CAMERA, E_LEFT };
struct Reg { EvKind k; int trig, player = -1, a = 0, b = 0; int32_t s = 0; int64_t period = 0, next = 0; int unit = 0; };

enum { NPROP = 80, NPL = 16 };
// What the player looks at. Values glide to their goals in game time.
struct Glide { double v = 0, from = 0, to = 0; int64_t t0 = 0, t1 = 0; void go(double x, double sec, int64_t now) { from = v; to = x; t0 = now; t1 = now + (int64_t)(sec * 1000); if (sec <= 0) v = x; } };
inline double at(const Glide &g, int64_t n) { if (n >= g.t1) return g.to; if (n <= g.t0) return g.from; double u = (double)(n - g.t0) / (g.t1 - g.t0); return g.from + (g.to - g.from) * u; }
struct Cue { enum Kind { PLAY, STOP, MUTE, UNMUTE, MUSIC, QUIET } k = PLAY; std::string id; int handle = 0; bool at = false; float x = 0, y = 0, vol = 1; };    // something to hear
// How something looks beyond the rules: a model the script put up, or what it did to the looks of a unit.
struct Actor {
    std::string name, model, anim, spot;
    bool alive = true, hidden = false, loop = true, mute = false;     // mute: no picture for it, already reported
    int unit = 0, main = 0, scope = 0, team = -1;          // unit: what it is fixed to; main: the unit whose own look this is
    uint32_t rgb = 0;                                        // team colour given as a colour, 0 = none
    double x = 0, y = 0, h = 0, face = 270;
    float tint[3] = {1, 1, 1};
    Glide size, opacity;
    int64_t born = 0, animAt = 0;
    Actor() { size.v = size.from = size.to = opacity.v = opacity.from = opacity.to = 1; }
};
struct View { Glide x, y, par[16]; bool locked = false, bounded = false; double b[4] = {}; };
struct Msg { int64_t at; int area; std::string text; };
struct Control {
    int type = 0, dialog = 0, parent = 0;
    bool alive = true;
    int32_t v[NPROP] = {};
    std::map<int, int32_t> own;                 // player << 8 | property
    uint32_t vis = 0xFFFF;
    std::vector<int32_t> items;
    std::string hook;
    float seeThrough = 0, stFrom = 0; int64_t st0 = 0, st1 = 0;      // transparency in percent, and a running fade
};
struct Dialog {
    bool alive = true, full = false, image = true;
    int w = 0, h = 0, anchor = 0, x = 0, y = 0, rel = 0, relAnchor = 0, unit = 0, prio = 0;
    int32_t alpha = 0;
    uint32_t vis = 0;
    std::string attach;
    std::vector<int> ctl;
};
struct Pt { int32_t x, y, face, h; };
struct Rgn { struct S { bool add, circle; int32_t a, b, c, d; }; std::vector<S> s; bool all = false; };
struct Unit {
    int32_t type = 0, x = 0, y = 0, face = 0, h = 0;
    int owner = 0, color = -1;
    bool alive = true, removed = false;
    bool stand = false;                          // a placeholder ("precursor") an effect made, such as where a knockback lands: no real unit
    int32_t prop[47] = {};
    std::map<int32_t, int> beh;
    std::map<int, int32_t> custom;
    std::set<int> stateOn, stateOff;
    std::vector<int> cargo;
    uint32_t selected = 0;
    int in = 0;
    int64_t goneAt = 0;                          // when it died or was removed
};
struct Tag { int32_t text = 0; int x = 0, y = 0, unit = 0, h = 0; bool alive = true; };
struct Ord { std::string abil; int cmd = 0, kind = 0, x = 0, y = 0, unit = 0; };

struct Battle;
class Host {
    friend struct Battle;
    friend struct NetEnv;                        // training matches, src/net
public:
    std::shared_ptr<Battle> battle;
    gx::VM vm;
    Catalog cat;
    int64_t now = 0;                             // game time in ms
    uint32_t seed = 12345;
    bool allComputers = false;                                  // for matches without a human
    std::vector<std::string> reports;                           // lines written by the computer players, when asked for
    std::map<std::string, int> weights;                         // how well cards and choices did in practice matches, 1000 = average
    int human = 1, players = 8;
    std::map<std::string, std::string> options;  // lobby options
    std::vector<std::string> log;
    std::map<std::string, int> errorCount;
    std::unordered_map<std::string, std::string> strings;
    std::unordered_map<std::string, int> consts;
    std::string bankDir, playerId = "local-1";

    std::vector<Trig> trigs{1};
    std::vector<Reg> regs;
    std::map<int, std::unique_ptr<Job>> jobs;
    std::vector<Dialog> dialogs{1};
    std::vector<Control> controls{1};
    std::vector<Pt> points{1};
    std::vector<Rgn> regions{1};
    std::vector<Unit> units{1};
    std::vector<std::vector<int>> groups{1};
    std::vector<Tag> tags{1};
    std::vector<Actor> actors{1};
    std::unordered_map<int, int> mainActor;      // unit -> the actor that carries changes to its look
    std::vector<Cue> cues;                       // to be taken away by whoever plays them
    void hear(const std::string &id, float vol = 1) { if (cues.size() < 400) { Cue c; c.id = id; c.vol = vol; cues.push_back(c); } }
    void hearAt(const std::string &id, double x, double y, float vol = 1) { if (cues.size() < 400) { Cue c; c.id = id; c.vol = vol; c.at = true; c.x = (float)x; c.y = (float)y; cues.push_back(c); } }
    int mapW = 168, mapH = 256;
    std::function<void(const std::string &)> onMessage;
    View view;
    uint64_t frames = ~0ull;                     // which of the standard screen parts are shown to the player
    std::string light;                           // the light setting the script chose
    bool worldShown = true;
    int ended = 0;                               // the match is over for the player: 1 won, 2 lost, 3 neither
    double fade = 0, fadeFrom = 0, fadeTo = 0; int64_t fade0 = 0, fade1 = 0;      // 1 = black
    std::vector<Msg> msgs;
    std::string stats;                           // values in use, for the log
    std::function<bool(int unit, const std::string &attach, float &x, float &y)> onScreen;      // a unit in interface space; set by the renderer
    void scroll(double dx, double dy);           // the player moves the camera

    // roots: directories with script includes; data: directories with GameData and text, in load order
    bool saveRules(const std::string &file, const std::set<std::string> &kinds) const;    // after load: everything it read, as one file
    bool loadRules(const std::string &file);
    bool loadWeights(const std::string &file, const std::string &before = "");      // what was learned; load() takes weights.tsv of the script folder by itself
    bool load(const std::vector<std::string> &roots, const std::vector<std::string> &data, const std::string &mapDir);
    void begin();                                // InitMap and the map-start triggers
    std::function<void(int unit)> onMade;                    // a unit has been made
    std::function<void(int unit, int by)> onGone;            // a unit has died or was removed
    void advance(int ms);                        // run game time

    // input, shared by mouse, touch and pad. Screen space is the map's own 1600 x 1200 interface grid.
    void click(int control, int kind = 0);                  // kind: 0 clicked, 6 and 7 the pointer came and went
    void choose(int control, int item);                     // an entry of a list, from 1
    void chat(const std::string &s);
    void key(int k, bool down);
    void selectUnit(int u);
    void smart(int unit, double x, double y);    // the right button: send the selected units to a place or at a unit
    int controlAt(int player, int x, int y, int screenW, int screenH) const;
    bool visible(int control, int player) const;
    int32_t prop(int control, int p, int player) const;
    void rect(int control, int player, int screenW, int screenH, float out[4]) const;
    void dialogRect(int d, int screenW, int screenH, float out[4]) const;
    const std::string &text(int32_t s) const { return vm.cstr(s); }

    int32_t unitName(const std::string &type);
    int spawn(int trig, const Ctx &c, int parent = 0);
    void fire(EvKind k, const Ctx &c, const std::function<bool(const Reg &)> &match = nullptr);

private:
    std::vector<int> regsOf[24];                  // registrations by event kind
    size_t regsSeen = 0;
    mutable std::unordered_map<int32_t, uint64_t> typeFlags;
    Job *cur = nullptr;
    int nextJob = 1;
    int lastUnit = 0, lastGroup = 0, lastDialog = 0, lastControl = 0, lastBank = 0, lastTag = 0, lastPortrait = 0, lastCargo = 0, lastActor = 0, lastSound = 0;
    std::map<int, std::string> site;             // scope -> the attachment point named last
    int actorOf(int unit);
    void actorSend(int a, const std::string &msg);
    std::map<int, int> pointIds, regionIds, unitIds;
    std::map<std::string, int32_t> table, players_;
    std::unordered_map<std::string, std::string> override_;
    std::map<int, std::map<std::string, int32_t>> tokens;
    std::vector<uint32_t> pgroups{0};
    std::vector<uint32_t> colors{0};
    std::vector<Ord> orders{1};
    std::vector<std::array<int, 4>> filters{1};
    std::vector<std::array<int32_t, 16>> cams{1};
    struct Timer { int64_t end = 0; };
    std::vector<Timer> timers{1};
    struct Bank { std::string name; int player; std::map<std::string, std::string> v; };
    std::vector<Bank> banks{1};
    std::map<int, std::string> catalogName;
    std::map<int, std::string> attrName;

    void loadText(const std::string &dir);
    std::map<std::string, std::string> mapFile, sources;        // map files and scripts as read, kept for saveRules
    void loadObjects();
    void twister();
    int32_t oneLetter[256] = {};
    bool finish();
    void runJob(Job &j);
    void bindAll();
public:
    int makeUnit(const std::string &type, int owner, int32_t x, int32_t y, int32_t face);
    int C(const char *n) const { auto i = consts.find(n); return i == consts.end() ? -999 : i->second; }
private:
    // Values the script makes by the thousand. collect() finds the ones nothing refers to any more; their slots are used again.
    enum { F_POINT, F_MASK, F_GROUP, F_COLOR, F_ORDER, F_FILTER, F_UNIT, F_CONTROL, F_DIALOG, F_REGION, F_CAM, F_TAG, F_ACTOR, F_KINDS };
    std::vector<int> spare[F_KINDS];
    int64_t nextCollect = 0;
    template <class T> int keep(std::vector<T> &v, int kind, typename std::vector<T>::value_type x) {
        auto &f = spare[kind];
        if (f.empty()) { v.push_back(std::move(x)); return (int)v.size() - 1; }
        int i = f.back();
        f.pop_back();
        v[i] = std::move(x);
        return i;
    }
    int point(int32_t x, int32_t y) { return keep(points, F_POINT, {x, y, 0, 0}); }
    int colour(uint32_t c) {                                  // equal colours are the same value for the script, so each exists once
        for (size_t i = 1; i < colors.size(); i++) if (colors[i] == c) { auto &f = spare[F_COLOR]; f.erase(std::remove(f.begin(), f.end(), (int)i), f.end()); return (int)i; }
        return keep(colors, F_COLOR, c);
    }
    int mask(uint32_t m) { return keep(pgroups, F_MASK, m); }
    int group(std::vector<int> g) { return keep(groups, F_GROUP, std::move(g)); }
    int newOrder(const Ord &o) { return keep(orders, F_ORDER, o); }
    void collect();
    bool inside(int rgn, int32_t x, int32_t y) const;
    bool filterOk(int f, const Unit &u) const;
    void killUnit(int u, int killer, bool remove, int how = 0);
    std::string fieldOf(int c, const std::string &id, const std::string &path, int player) const;
    int32_t number(const std::string &kind, const std::string &id, const std::string &path, double def = 0) const;
    void setProp(int c, int p, int grp, int32_t v);
};
