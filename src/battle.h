// Battle rules on top of the Host: see battle.cpp (units, weapons, abilities) and battle_fx.cpp (effects, conditions, behaviours, damage).
#pragma once
#include "host.h"

struct P2 { double x = 0, y = 0; };
struct Filter { uint64_t req = 0, exc = 0; };
struct Loc { uint8_t who = 3; bool point = false; std::string eff; };           // 0 caster, 1 source, 2 origin, 3 target, 4 nothing

struct UDef {                                       // what the rules need to know about a unit type
    std::string id;
    double speed = 0, radius = .375, sep = .375, height = 0, shieldDelay = 0, accel = 1000, turn = 720, turnStill = 720;
    bool air = false, untargetable = false, invulnerable = false;
    std::string response = "Acquire";               // what it does when it is hit
    int priority = 0;
    uint64_t mask = 0;
    std::vector<std::string> attrs, weapons, innate, abils;
    std::vector<bool> turret;                       // per weapon: aims on its own
    bool can(const std::string &a) const { for (auto &x : abils) if (x == a) return true; return false; }
};
struct GDef {                                       // a magazine, or a building that trains by itself
    std::string id, unit, make, release, needs, effect;
    int32_t sid = 0;
    bool trains = false, external = false, builds = false;
    double time = 0, leash = 12;
    int start = 0, most = 0, atOnce = 1;
    std::vector<double> angles;
    std::vector<std::string> units;                 // what is trained
};
struct Make { const GDef *d = nullptr; std::vector<int> units; double due = 0, capAt = -1; int cap = 0; };
struct WDef {
    std::string id, effect;
    double period = 1, point = 0, back = 0, range = 0, minRange = 0, scan = 0, early = 0, late = 0, arc = 0, slop = 1;
    Filter f, acq;
    bool hidden = false, melee = false, linked = true, moving = false, anyThreat = false, free = false, once = false;      // free: fires without an order to attack
    int sort = 0;                                   // 1: by angle, 2: by distance from the last victim
};

struct VDef {                                       // a condition, read once
    enum C { ALWAYS, COMBINE, COUNT, TYPE, FILTERS, VITAL, RANGE, REQUIRE, MOVER, STATE, MARKER, QUEUE, ORDERS, INRANGE, FIRING, ORDERRANGE, HURT, FIELD, WEAPONTYPE, AREA, COOLDOWN, SPEED, DETECTED, IF } c = ALWAYS;
    std::string id, op, a, b;
    double v = 0;
    bool any = false, neg = false, find = true, mine = false, queued = false;
    int32_t beh = 0;
    Loc u, w;
    Filter f;
    std::vector<const VDef *> list;
    std::vector<const Xml *> x;
};
using Conds = std::vector<const VDef *>;

struct BDef {
    bool known = false, buff = false, response = false, fatal = false, attacker = false, perCaster = false, paced = false;
    int stack = 1, periods = 0;
    double duration = 0, durationMore = 0, period = 0, chance = 0, modFraction = 1, modAmount = 0, modLimit = 0, clampMax = 0, clampMin = 0, minimum = 0, cool = 0, deathChance = 0;
    std::string initial, periodic, expire, final, handled, needs, death, coolKey;
    Conds disable, remove;
    std::vector<std::string> weaponOff, weaponOn, weaponAdd, abilOff, abilOn, effOnly, effNot;
    std::vector<int32_t> behOff;
    std::set<std::string> flags, classOff, kindOff;
    Filter who;
    std::map<std::string, double> n;
};

struct Node;
using NodeP = std::shared_ptr<Node>;
struct Node {                                       // one running effect and the chain that led to it
    std::string eff;
    NodeP up;
    int caster = 0, source = 0, target = 0, player = 0;
    int32_t abil = 0;                               // the ability that started it
    int cast = 0;                                   // which shot or cast this belongs to
    bool once = false;                              // the same shot strikes nobody twice
    bool weapon = false;                            // fired by a weapon, and still in the hands of the one who fired
    P2 c, s, t;
};
struct ADef {                                       // an ability as far as units use it in a fight
    enum Kind { TARGET, INSTANT, AUGMENT, MORPH, OTHER } kind = OTHER;
    std::string id, cls, effect, prepEffect, needs, key, chargeKey, to, marker;
    int32_t sid = 0;
    bool known = false, automatic = false, defensive = false, moves = false, transient = false, firm[4] = {};      // firm: prep, cast, channel, finish cannot be interrupted
    double range = 5, slop = 1, scan = 5, arc = 0, prep = 0, finish = 0, energy = 0, life = 0, shields = 0, cool = 0, chargeTime = 0, morph = 0, morphMore = 0, morphSwitch = -1;     // morphSwitch: when the stats (and so the type) change, the Stats section's delay
    int chargeMax = 0, chargeStart = 0, chargeUse = 0, countMin = 0, countMax = 0;
    Filter f, tf;
    Conds valid;
    std::vector<std::string> sorts, start;
};
struct Mark { int32_t link; int by; double until; int cast = 0; };
struct Heal { int target = 0; std::string eff; int32_t abil = 0; int vital = 0; double range = 4, rate = 0, cost = 0; };
struct Where { int unit = 0; P2 p; };
struct BInst { const BDef *def = nullptr; int count = 0, left = 0; double start = 0, until = 0, nextPeriod = 0, used = 0; bool off = false, answering = false; NodeP from; };   // answering: its response is running, it does not answer what that does
struct Mods {
    std::set<std::string> flags, weaponOff, weaponOn, abilOff, abilOn, classOff;
    std::vector<std::string> weaponAdd;
    std::vector<int32_t> response;
    std::vector<std::pair<std::string, double>> death;
    std::map<std::string, double> n;
    uint64_t hint = 0;                              // one bit per flag, so that most questions end without comparing text
    static uint64_t bitOf(const char *f, size_t n) { return 1ull << ((n * 7 + (uint8_t)f[0] + (uint8_t)f[n - 1] * 3 + (uint8_t)f[n / 2] * 5) & 63); }
    void set(const std::string &f) { if (!f.empty()) { flags.insert(f); hint |= bitOf(f.c_str(), f.size()); } }
    __attribute__((always_inline)) bool has(const char *f) const { return (hint & bitOf(f, __builtin_strlen(f))) && flags.count(f); }
    double get(const std::string &k, double d = 0) const { if (n.empty()) return d; auto i = n.find(k); return i == n.end() ? d : i->second; }
};
enum ActKind { A_MOVE, A_ATTACK, A_STOP, A_CAST, A_HOLD };
struct Act { ActKind kind = A_MOVE; Ord o; bool self = false; };      // self: the unit decided it on its own
struct Arm { const WDef *d; double reach, period; bool turret; };     // a weapon as this unit carries it now, upgrades included
struct US {                                         // battle state of one unit
    std::vector<Arm> arms;
    double pace = 0, regen[3] = {};
    const UDef *def = nullptr;
    int32_t type = 0;
    std::vector<Act> q;
    std::vector<double> cool;
    std::map<std::string, double> cd;
    std::set<std::string> abilOff;
    std::map<int32_t, BInst> b;
    std::map<std::pair<int32_t, int>, double> own;  // behaviours that each caster places for itself: until when
    Mods m;
    bool dirty = true;
    int target = 0, swingAt = 0, stuck = 0, side = 0, hitBy = 0;
    P2 aim;                                         // where its last shot went
    double called = -9, swing = 0, swungAt = -9, fired = -9, moving = -9, hurt = -99, look = 0, diedAt = -9, progressAt = 0, scale = 1, swingReach = 0;
    std::string swingWith, merge, morphTo;
    P2 progress;
    double maxAdd[3] = {};
    double rush = 0, back = 0, busy = 0, castAt = 0, autoAt = 0, morphAt = 0, morphSwitchAt = 0, rate = 1;
    bool morphed = false;                           // changing shape: already of the new type (its stats switched), still busy until morphAt
    double builtAt = 0, buildFrom = 0;                // still forming (a merged archon): does nothing, life and shields grow from a tenth
    std::vector<Mark> marks;
    std::map<std::string, std::pair<int, double>> charges;
    Heal heal;
    std::vector<Make> makes;
    bool fitted = false, external = false, released = false;          // fitted: its magazines are set up; external: ammunition that waits beside its keeper
    int keeper = 0;                                 // ammunition: whose
    double angle = 0, leash = 12;
    int beams = 0, channels = 0;                    // running effects that last as long as the unit keeps at it: from its weapon, from an ability
    int32_t channelOf = 0;
};
struct Phase { enum { GUIDED, THROWN, BALLISTIC } how = GUIDED; double start = -1, gain = -1, top = -1, time = 0, out0 = 0, out1 = 0, ahead = 1; };      // a part of a missile's flight; out: how far it goes (less than 0: how far before the victim it ends)
using MDef = std::vector<Phase>;
struct Missile { NodeP n; std::string eff, ammo; P2 p, to, dir; int target = 0; double speed = 10, h = 0, age = 0; bool done = false; int id = 0, ride = 0; const MDef *way = nullptr; int at = 0; double gone = 0, out = 0, since = 0; };       // ride: the unit that flies itself
struct Persist { NodeP n; std::string eff; Conds valid; std::vector<std::string> effs; std::vector<double> periods; std::vector<P2> off; P2 dir; int count = 0, at = 0, hold = 0; double next = 0, end = 0; bool done = false, cancelled = false, endless = false, channel = false; };

struct Merge { int a, b; std::string to; double time, since; };     // the two walk together, then the new unit forms for time seconds
struct Eye { double x, y, r; int owner; };

struct Battle {
    enum { CELL = 4, GW = 64, GH = 64 };
    Host &h;
    std::vector<US> us;
    std::vector<int> live;
    std::vector<std::vector<int>> grid;
    std::vector<uint32_t> owners;                   // per grid cell: which players have units there
    std::vector<Missile> missiles;
    std::vector<Persist> persists;
    std::map<std::string, MDef> mdefs;
    const MDef &mdef(const std::string &mover);
    double fly(Missile &m, double dt, double near);                // moves it on; returns how far it still has to go
    void answer(int u, int foe, bool help);                        // whoever is hit turns on the attacker, and friends close by do so too
    bool strafe(int u);                                            // fires while on the move
    std::vector<Merge> merges;
    std::vector<Eye> eyes;                          // who can see what is hidden, and where
    std::set<int> timed;
    std::vector<int> kept;                          // ammunition, inside and out
    int shotNo = 0;
    bool dry = false;                               // the last shot found no ammunition
    std::function<void(int, int, const std::string &, double, double, double)> onHit;      // for looking into a fight: who, by whom, which effect, damage, life and shields left
    std::string ask;                                // an effect to report on: which condition stopped it
    uint32_t ally[NPL];
    std::map<std::string, int> level[NPL], missing;                 // missing: data types that are not simulated yet, by use
    std::unordered_map<std::string, double> up[NPL];
    std::map<std::string, double> knob;             // values to try out while comparing with the original
    int firstLive = 1, depth = 0;
    double bonus = 0;                               // on top of the next damage effect (UnitDamage)
    int64_t shots = 0, hits = 0, deaths = 0, casts = 0, effects = 0, launched = 0;
    double total = 0;

    std::function<void(const std::string &effect, const Node &n, bool over)> onEffect;         // for looks and sounds
    std::function<void(int unit, int32_t behavior, bool on)> onBehavior;
    std::function<void(const std::string &abil, const char *stage, const Node &n)> onAbil;       // Prep, Cast, Channel
    explicit Battle(Host &host);
    double t() const { return h.now / 1000.0; }
    double tune(const char *k, double d) const { if (knob.empty()) return d; auto i = knob.find(k); return i == knob.end() ? d : i->second; }
    void step(double dt);
    void place(int u);                           // move a new unit to the nearest free spot
    void fresh(int u);
    void innate(int u);                          // what a unit of its type always carries
    void refs(const std::function<void(int32_t)> &see);
    bool order(int u, const Ord &o, int queue);
    bool groupOrder(std::vector<int> g, Ord o, int queue);
    void addBehavior(int u, int32_t b, int n, const NodeP &from, double duration);
    void dropBehavior(int u, int32_t b, int n, bool expired);
    void run(const std::string &effect, const Node &from);
    void upgrade(int player, const std::string &id, int levels);
    int canHit(int u, int v);
    bool there(int u) const;
    bool enemies(int a, int b) const;
    US &st(int u);
    std::vector<std::string> weapons(int u);
    const UDef &udef(const std::string &id);

    std::unordered_map<std::string, std::pair<bool, std::string>> strCache;
    std::unordered_map<std::string, std::vector<const Xml *>> listCache;
    std::unordered_map<std::string, std::vector<std::string>> nameCache;
    std::unordered_map<std::string, Loc> locCache;
    std::unordered_map<std::string, Conds> condCache;
    std::unordered_map<std::string, uint64_t> bits;
    std::unordered_map<std::string, Filter> filterCache;
    std::map<std::string, UDef> udefs;
    std::map<std::string, WDef> wdefs;
    std::map<std::string, BDef> bdefs;
    std::map<std::string, ADef> adefs;
    std::map<std::string, VDef> vdefs;
    std::unordered_map<const UDef *, std::vector<const ADef *>> autoOf;
    std::map<std::string, GDef> gdefs;
    std::unordered_map<const UDef *, std::vector<const GDef *>> makersOf;
    std::map<std::pair<int, std::string>, std::pair<double, bool>> allow;
    bool autoing = false;                             // the cast under way was chosen by the unit itself
    const ADef *askAbil = nullptr;                  // whose markers a condition asks about
    const std::string *askEff = nullptr;
    uint64_t bSelf, bPlayer, bNeutral, bAlly, bEnemy, bVisible, bDead, bHidden, bInv, bStasis, bCloak, bBury, bHallu, bSummon, bUncom, bPassive, bBenign;

    double rnd() { h.seed ^= h.seed << 13; h.seed ^= h.seed >> 17; h.seed ^= h.seed << 5; return (h.seed >> 4) / 268435456.0; }
    const std::string &str(const char *kind, const std::string &id, const std::string &path);
    std::string str(const char *kind, const std::string &id, const std::string &path, const char *def) { auto &s = str(kind, id, path); return s.empty() ? def : s; }
    double num(const char *kind, const std::string &id, const std::string &path, double def = 0, int player = -1);
    bool flag(const char *kind, const std::string &id, const std::string &path);
    const std::vector<const Xml *> &list(const char *kind, const std::string &id, const char *field);
    const std::vector<std::string> &names(const char *kind, const std::string &id, const char *field);
    const Loc &loc(const char *kind, const std::string &id, const char *field, const char *def);
    static Loc locOf(const std::string &who, const std::string &eff);
    const Conds &conds(const char *kind, const std::string &id, const char *field);
    uint64_t bit(const std::string &n);
    Filter filter(const std::string &s);
    const WDef &wdef(const std::string &id);
    const BDef &bdef(const std::string &id);
    const ADef &adef(const std::string &id);
    const VDef &vdef(const std::string &id);
    bool allied(int a, int b) const;
    uint64_t maskOf(int u);
    bool passes(const Filter &f, int u, int caster, int player);
    bool seen(int v, int player);
    void recompute(int u);
    void changed(int u, int32_t b, int count, int kind);
    void stepBehaviours();
    Node here(const NodeP &from, int u);
    void place(P2 &p, int u);
    Where where(const Node &n, const Loc &l);
    Where whereOf(const Node &n, const char *kind, const std::string &id, const char *field, const char *def) { return where(n, loc(kind, id, field, def)); }
    double require(const std::string &node, int player, int depth = 0);
    bool met(int player, const std::string &requirement);
    int reqUnit = 0;                                  // the unit that requirements counting "at unit" look at (a validator's caster)
    bool metAt(int u, const std::string &requirement) { int was = reqUnit; reqUnit = tune("atunit", 1) > .5 ? u : 0; bool r = met(u > 0 && u < (int)h.units.size() ? h.units[u].owner : 0, requirement); reqUnit = was; return r; }
    std::map<std::string, bool> perUnitReq;           // requirements with a count "at unit" in them: these are never kept per player
    bool perUnit(const std::string &node, int depth = 0);
    bool check(const VDef &v, const Node &n);
    bool all(const Conds &l, const Node &n) { for (auto v : l) if (!check(*v, n)) return false; return true; }
    bool valid(const std::string &effect, const Node &n);
    bool doing(int u, const std::string &abil, int cmd, bool queued, int target);
    std::vector<std::pair<double, int>> around(double x, double y, double r);
    void runOn(const std::string &eff, const NodeP &from, int u);
    void damage(const std::string &id, const Node &n);
    void strike(int u, double amount, const std::string &kind, const std::string &eff, const Node &n, bool sure = false);
    void sorted(const std::vector<std::string> &sorts, std::vector<std::pair<double, int>> &l, const Node &n);
    void mark(int v, int32_t link, int by, double until);
    void cut(int u, int hold);                                           // ends what the unit keeps up: 1 its beams, 2 its channelled abilities

    bool cast(int u, const Ord &o);
    void morph(int u, const std::string &to);
    void startMorph(int u, const ADef &a);
    const std::vector<const ADef *> &autos(const UDef &d);
    bool mayUse(int u, const ADef &a);
    std::string whyNot(int u, const ADef &a);                   // what keeps a unit from using an ability, for ask=audit
    void audit(const std::string &what, const std::string &abil, int u) { if (ask == "audit" && u > 0 && u < (int)us.size() && us[u].def) missing["audit " + abil + " " + us[u].def->id + " " + what]++; }
    void pay(int u, const ADef &a);
    bool autocast(int u);
    void augment(int u, int v);
    const std::vector<const GDef *> &makers(const UDef &d);
    int room(int player, const GDef &d);                                 // how much of its ammunition a unit may hold
    void load(int u, size_t k);
    void supply(int u);
    bool escorting(int u, double dt);                                    // ammunition that is out: true when it has nothing to shoot at
    void sweep();
    bool healing(int u, double dt);
    const std::vector<Arm> &arms(int u) { US &s = st(u); if (s.dirty) recompute(u); return us[u].arms; }
    int pick(int u, int v, double dist);                                 // the weapon to use on somebody this far away
    int priority(int u, int v);
    int acquire(int u, int above = -1000000);
    double gap(int u, int v);                                            // between the edges of two units
    double speedOf(int u);
    double rateOf(int u);                                                // how much faster than normal it attacks
    bool moveTo(int u, double x, double y, double stop, double dt);
    double turn(int u, double dx, double dy, double dt);                 // turns as fast as it can; what is left, in degrees
    void stepUnit(int u, double dt);
    void stepPersists();
    bool stalled(int u);
    void sidestep(int u);
    void separate();
    double upgraded(const char *kind, const std::string &id, const std::string &path, int player);
};

// small helpers for both files
static inline std::vector<std::string> split(const std::string &s, char c) {
    std::vector<std::string> o;
    for (size_t i = 0; i <= s.size(); ) { size_t e = s.find(c, i); if (e == std::string::npos) e = s.size(); if (e > i) o.push_back(s.substr(i, e - i)); i = e + 1; }
    return o;
}
static inline double len(double x, double y) { return __builtin_sqrt(x * x + y * y); }
static inline const std::string *at(const Xml *x, const char *k) { return x ? x->get(k) : nullptr; }
static inline std::string val(const Xml *x) { if (auto v = at(x, "value")) return *v; if (auto v = at(x, "Link")) return *v; return ""; }
static inline const Xml *kid(const Xml *x, const char *n) { if (x) for (auto &k : x->kids) if (k.name == n) return &k; return nullptr; }
static inline double attrNum(const Xml *x, const char *n, double d = 0) {          // written as an attribute or as a child element
    if (auto v = at(x, n)) return atof(v->c_str());
    auto k = kid(x, n);
    return k ? atof(val(k).c_str()) : d;
}
static inline std::string attrStr(const Xml *x, const char *n) { if (auto v = at(x, n)) return *v; return val(kid(x, n)); }
