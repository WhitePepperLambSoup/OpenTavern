// The engine functions behind the map script.
#include "battle.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>

using gx::fl;
using gx::fx;
static const double RAD = 3.14159265358979 / 180;

// ---------------------------------------------------------------- jobs and events
void Host::runJob(Job &j) {
    Job *was = cur;
    cur = &j;
    vm.run(j.t);
    cur = was;
}
int Host::spawn(int trig, const Ctx &c, int) {
    if (trig <= 0 || trig >= (int)trigs.size() || trigs[trig].fn < 0) return 0;
    if (vm.trace) vm.trace->push_back(trigs[trig].fn);
    if (jobs.size() > 4000) return 0;
    auto j = std::make_unique<Job>();
    j->id = nextJob++;
    j->c = c;
    j->c.trig = trig;
    j->t = vm.start(trigs[trig].fn, {1, 1});
    Job *p = j.get();
    int id = p->id;
    jobs[id] = std::move(j);
    runJob(*p);
    if (p->t.done) { jobs.erase(id); return 0; }
    return id;
}
void Host::fire(EvKind k, const Ctx &c, const std::function<bool(const Reg &)> &match) {
    for (; regsSeen < regs.size(); regsSeen++) regsOf[regs[regsSeen].k].push_back((int)regsSeen);
    for (size_t q = 0, n = regsOf[k].size(); q < n; q++) {
        int i = regsOf[k][q];
        if (!trigs[regs[i].trig].on) continue;
        if (regs[i].player >= 0 && regs[i].player < NPL && regs[i].player != c.player && c.player >= 0) continue;   // 16 = any player
        if (match && !match(regs[i])) continue;
        spawn(regs[i].trig, c);
    }
}
void Host::begin() {
    gx::Thread t = vm.start(vm.initFunc);
    vm.run(t);
    vm.call("InitMap");
    fire(E_INIT, Ctx{});
}
// Find values nothing refers to. Script memory has no type marks at run time, so any number that could be such a
// value counts as a reference: a few slots may be kept too long, none is ever freed too early.
void Host::collect() {
    std::vector<std::vector<bool>> live(F_KINDS);
    const size_t size[F_KINDS] = {points.size(), pgroups.size(), groups.size(), colors.size(), orders.size(), filters.size(), units.size(), controls.size(), dialogs.size(), regions.size(), cams.size(), tags.size(), actors.size()};
    for (int k = 0; k < F_KINDS; k++) { live[k].resize(size[k]); for (int i : spare[k]) live[k][i] = true; }        // already spare
    // a unit that has been gone for a while leaves every group, as in the original
    for (auto &g : groups) g.erase(std::remove_if(g.begin(), g.end(), [&](int u) { auto &q = units[u]; return !q.alive && (!q.goneAt || now - q.goneAt > 60000); }), g.end());
    std::vector<int> grey;
    auto see = [&](int32_t v) {
        if (v <= 0) return;
        for (int k = 0; k < F_KINDS; k++) if ((size_t)v < size[k] && !live[k][v]) { live[k][v] = true; if (k == F_GROUP) grey.push_back(v); }
    };
    static const std::map<std::string, std::vector<int>> kinds = {{"unit", {F_UNIT}}, {"unitgroup", {F_GROUP}}, {"point", {F_POINT}}, {"region", {F_REGION}}, {"playergroup", {F_MASK}}, {"color", {F_COLOR}},
        {"order", {F_ORDER}}, {"unitfilter", {F_FILTER}}, {"camerainfo", {F_CAM}}, {"actor", {F_ACTOR}}, {"actorscope", {F_ACTOR}}, {"int", {F_CONTROL, F_DIALOG, F_TAG}}};
    std::vector<const std::vector<int> *> of;
    for (auto &n : vm.slotName) { auto i = kinds.find(n); of.push_back(i == kinds.end() ? nullptr : &i->second); }
    auto seeAs = [&](int k, int32_t v) { if (v > 0 && (size_t)v < size[k] && !live[k][v]) { live[k][v] = true; if (k == F_GROUP) grey.push_back(v); } };
    if (vm.slot.size() != vm.mem.size()) { for (int32_t v : vm.mem) see(v); }
    else for (size_t i = 0; i < vm.mem.size(); i++) if (auto *l = of[vm.slot[i]]) for (int k : *l) seeAs(k, vm.mem[i]);
    for (auto &j : jobs) {
        for (int32_t v : j.second->t.st) see(v);
        auto &c = j.second->c;
        for (int32_t v : {c.unit, c.unit2, c.control, c.order, c.amount}) see(v);
    }
    for (auto &x : table) see(x.second);
    for (auto &x : players_) see(x.second);
    for (auto &x : pointIds) see(x.second);
    for (auto &x : unitIds) see(x.second);
    for (auto &r : regs) { see(r.a); see(r.b); see(r.s); see(r.unit); }
    for (int v : {lastUnit, lastGroup, lastControl, lastCargo}) see(v);
    for (size_t i = 1; i < dialogs.size(); i++) { auto &d = dialogs[i]; if (!d.alive) continue; see((int32_t)i); see(d.unit); see(d.rel); for (int c : d.ctl) if (controls[c].alive) see(c); }
    for (auto &x : regionIds) see(x.second);
    for (size_t i = 1; i < tags.size(); i++) if (tags[i].alive) see((int32_t)i);
    for (auto &t : tags) see(t.unit);
    for (size_t i = 1; i < actors.size(); i++) if (actors[i].alive && actors[i].main && !units[actors[i].main].alive && now - units[actors[i].main].goneAt > 60000) { mainActor.erase(actors[i].main); actors[i].alive = false; }
    for (size_t i = 1; i < actors.size(); i++) if (actors[i].alive) seeAs(F_ACTOR, (int32_t)i);
    for (int v : {lastActor}) if (v > 0) seeAs(F_ACTOR, v);
    for (size_t i = 1; i < units.size(); i++) {
        auto &u = units[i];
        bool recent = u.goneAt && now - u.goneAt < 60000;
        if (u.alive || recent) see((int32_t)i);
        if (u.alive) { for (auto &c : u.custom) see(c.second); for (int c : u.cargo) see(c); see(u.in); }
    }
    if (battle) battle->refs(see);
    for (size_t i = 1; i < controls.size(); i++) if (controls[i].alive && dialogs[controls[i].dialog].alive) { see((int32_t)i); for (int p : {17, 5}) see(controls[i].v[p]); }
    while (!grey.empty()) { int g = grey.back(); grey.pop_back(); for (int u : groups[g]) see(u); }
    for (int k = 0; k < F_KINDS; k++) for (size_t i = 1; i < size[k]; i++) if (!live[k][i]) {
        spare[k].push_back((int)i);
        if (k == F_GROUP) std::vector<int>().swap(groups[i]);
        if (k == F_UNIT) { units[i] = Unit(); units[i].alive = false; units[i].removed = true; }
        if (k == F_CONTROL) { controls[i] = Control(); controls[i].alive = false; }
        if (k == F_DIALOG) { dialogs[i] = Dialog(); dialogs[i].alive = false; }
        if (k == F_REGION) regions[i] = Rgn();
        if (k == F_TAG) tags[i].alive = false;
        if (k == F_ACTOR) { actors[i] = Actor(); actors[i].alive = false; }
    }
    stats.clear();
    static const char *nm[] = {"points", "masks", "groups", "colors", "orders", "filters", "units", "controls", "dialogs", "regions", "cams", "tags", "actors"};
    for (int k = 0; k < F_KINDS; k++) stats += std::string(nm[k]) + " " + std::to_string(size[k] - spare[k].size()) + "/" + std::to_string(size[k]) + "  ";
    for (size_t i = 1; i < dialogs.size(); i++) { auto &l = dialogs[i].ctl; l.erase(std::remove_if(l.begin(), l.end(), [&](int c) { return !controls[c].alive || controls[c].dialog != (int)i; }), l.end()); }
}
void Host::advance(int ms) {
    static int odd = 0;
    for (int64_t end = now + ms; now < end; ) {
        const int step = 62 + (odd ^= 1);                   // 1/16 s of game time, as in the original
        now += step;
        if (now >= nextCollect) { if (nextCollect) collect(); nextCollect = now + 15000; }
        std::vector<int> due;
        for (auto &j : jobs) {
            if (j.second->waitFor) { if (!jobs.count(j.second->waitFor)) { j.second->waitFor = 0; due.push_back(j.first); } }
            else if (j.second->t.wake <= now) due.push_back(j.first);
        }
        for (int id : due) {
            auto i = jobs.find(id);
            if (i == jobs.end()) continue;
            Job *p = i->second.get();
            runJob(*p);
            if (p->t.done) jobs.erase(id);
        }
        if (battle) battle->step(.0625);
        auto glide = [&](Glide &g) { if (now >= g.t1) g.v = g.to; else if (now > g.t0) { double u = (double)(now - g.t0) / (g.t1 - g.t0); g.v = g.from + (g.to - g.from) * (1 - (1 - u) * (1 - u)); } };
        glide(view.x); glide(view.y);
        for (auto &g : view.par) glide(g);
        fade = now >= fade1 ? fadeTo : fadeFrom + (fadeTo - fadeFrom) * (now - fade0) / std::max<int64_t>(1, fade1 - fade0);
        for (size_t i = 0; i < regs.size(); i++)
            if (regs[i].k == E_PERIODIC && regs[i].next <= now) { regs[i].next += std::max<int64_t>(regs[i].period, step); if (trigs[regs[i].trig].on) spawn(regs[i].trig, Ctx{}); }
    }
}

// ---------------------------------------------------------------- input
int32_t Host::prop(int c, int p, int player) const {
    auto &o = controls[c];
    auto i = o.own.find(player << 8 | p);
    return i == o.own.end() ? o.v[p] : i->second;
}
bool Host::visible(int c, int player) const {
    for (; c; c = controls[c].parent) {
        auto &o = controls[c];
        if (!o.alive || !(o.vis >> player & 1)) return false;
        if (!o.parent) { auto &d = dialogs[o.dialog]; return d.alive && (d.vis >> player & 1); }
    }
    return false;
}
static void place(float px, float py, float pw, float ph, int anchor, float w, float h, float ox, float oy, float out[4]) {
    int ax = anchor % 3, ay = anchor / 3;
    out[0] = ax == 0 ? px + ox : ax == 1 ? px + (pw - w) / 2 + ox : px + pw - w - ox;
    out[1] = ay == 0 ? py + oy : ay == 1 ? py + (ph - h) / 2 + oy : py + ph - h - oy;
    out[2] = w; out[3] = h;
}
void Host::dialogRect(int d, int sw, int sh, float o[4]) const {
    auto &x = dialogs[d];
    float W = 1200.0f * sw / sh, H = 1200;                  // interface space is 1200 units high
    if (x.full) { o[0] = o[1] = 0; o[2] = W; o[3] = H; return; }
    if (x.unit) {                                           // carried by a unit
        float ux = -9000, uy = -9000;
        if (onScreen) onScreen(x.unit, x.attach, ux, uy);
        o[0] = ux - x.w * (x.anchor % 3) / 2.0f + x.x; o[1] = uy - x.h * (x.anchor / 3) / 2.0f + x.y; o[2] = (float)x.w; o[3] = (float)x.h;
        return;
    }
    if (x.rel && x.rel != d) {
        float b[4];
        dialogRect(x.rel, sw, sh, b);
        int ax = x.relAnchor % 3, ay = x.relAnchor / 3, mx = x.anchor % 3, my = x.anchor / 3;
        o[0] = b[0] + b[2] * ax / 2 - x.w * mx / 2.0f + x.x;
        o[1] = b[1] + b[3] * ay / 2 - x.h * my / 2.0f + x.y;
        o[2] = (float)x.w; o[3] = (float)x.h;
        return;
    }
    place(0, 0, W, H, x.anchor, (float)x.w, (float)x.h, (float)x.x, (float)x.y, o);
}
void Host::rect(int c, int player, int sw, int sh, float o[4]) const {
    auto &x = controls[c];
    float b[4];
    if (x.parent) rect(x.parent, player, sw, sh, b); else dialogRect(x.dialog, sw, sh, b);
    if (prop(c, 27, player)) { memcpy(o, b, sizeof b); return; }
    float w = (float)prop(c, 14, player), h = (float)prop(c, 15, player), ox = (float)prop(c, 19, player), oy = (float)prop(c, 20, player);
    int rel = prop(c, 17, player), an = prop(c, 16, player);
    if (rel > 0 && rel != c && rel < (int)controls.size()) {
        rect(rel, player, sw, sh, b);
        int ra = prop(c, 18, player);
        o[0] = b[0] + b[2] * (ra % 3) / 2 - w * (an % 3) / 2 + ox;
        o[1] = b[1] + b[3] * (ra / 3) / 2 - h * (an / 3) / 2 + oy;
        o[2] = w; o[3] = h;
        return;
    }
    place(b[0], b[1], b[2], b[3], an, w, h, ox, oy, o);
}
int Host::controlAt(int player, int x, int y, int sw, int sh) const {
    float ux = x * 1200.0f / sh, uy = y * 1200.0f / sh;
    int best = 0, bp = -1 << 30;
    for (int i = 1; i < (int)controls.size(); i++) {
        auto &c = controls[i];
        if (!c.alive || (c.type != 3 && c.type != 4 && c.type != 5 && c.type != 6) || !visible(i, player)) continue;
        if (!prop(i, 13, player)) continue;
        float r[4];
        rect(i, player, sw, sh, r);
        if (ux < r[0] || uy < r[1] || ux >= r[0] + r[2] || uy >= r[1] + r[3]) continue;
        int p = dialogs[c.dialog].prio * 1000 + prop(i, 35, player);
        if (p >= bp) { bp = p; best = i; }
    }
    return best;
}
void Host::click(int c, int kind) {
    if (c <= 0 || c >= (int)controls.size() || !visible(c, human)) return;
    Ctx x;
    x.player = human; x.control = c;
    fire(E_CONTROL, x, [&](const Reg &r) { return (!r.a || r.a == c) && (r.b == -1 || r.b == kind); });
}
void Host::choose(int c, int item) {
    if (c <= 0 || c >= (int)controls.size() || !visible(c, human) || item < 1 || item > (int)controls[c].items.size()) return;
    controls[c].own[human << 8 | 23] = item;
    click(c, 3);
}
void Host::scroll(double dx, double dy) {
    if (view.locked) return;
    double x = view.x.v + dx, y = view.y.v + dy;
    if (view.bounded) { x = std::min(std::max(x, view.b[0]), view.b[2]); y = std::min(std::max(y, view.b[1]), view.b[3]); }
    view.x.go(x, 0, now); view.y.go(y, 0, now);
}
void Host::chat(const std::string &s) {
    Ctx x;
    x.player = human; x.chat = vm.str(s);
    fire(E_CHAT, x, [&](const Reg &r) { const std::string &m = vm.cstr(r.s); return m.empty() || (r.a ? s == m : s.find(m) != std::string::npos); });
}
void Host::key(int k, bool down) {
    Ctx x;
    x.player = human; x.key = k;
    fire(E_KEY, x, [&](const Reg &r) { return (r.a == k || r.a == -1) && (r.b != 0) == down; });
}
void Host::smart(int unit, double x, double y) {
    if (!battle) return;
    for (int i = 1; i < (int)units.size(); i++) {
        if (!units[i].alive || units[i].owner != human || !(units[i].selected >> human & 1)) continue;
        Ord o;
        bool foe = unit > 0 && unit < (int)units.size() && units[unit].alive && battle->enemies(human, units[unit].owner);
        o.abil = foe ? "attack" : "move"; o.kind = foe ? 2 : 1; o.unit = foe ? unit : 0; o.x = fx(x); o.y = fx(y);
        battle->order(i, o, 0);
    }
}
void Host::selectUnit(int u) {
    for (size_t i = 1; i < units.size(); i++) units[i].selected &= ~(1u << human);
    if (u <= 0 || u >= (int)units.size()) return;
    units[u].selected |= 1u << human;
    Ctx x;
    x.player = human; x.unit = u;
    fire(E_SELECTED, x, [&](const Reg &r) { return (!r.unit || r.unit == u) && r.a; });
}

// ---------------------------------------------------------------- units and data
std::string Host::fieldOf(int c, const std::string &id, const std::string &path, int player) const {
    auto o = override_.find(std::to_string(c) + "|" + id + "|" + path + "|" + std::to_string(player));
    if (o != override_.end()) return o->second;
    auto k = catalogName.find(c);
    return k == catalogName.end() ? "" : cat.field(k->second, id, path);
}
int32_t Host::number(const std::string &kind, const std::string &id, const std::string &path, double def) const {
    std::string s = cat.field(kind, id, path);
    return fx(s.empty() ? def : atof(s.c_str()));
}
int32_t Host::unitName(const std::string &type) {
    std::string key = cat.field("unit", type, "Name");
    auto i = strings.find(key);
    if (i == strings.end()) i = strings.find("Unit/Name/" + type);
    return vm.str(i == strings.end() ? type : i->second);
}
int Host::makeUnit(const std::string &type, int owner, int32_t x, int32_t y, int32_t face) {
    Unit u;
    u.type = vm.str(type);
    u.owner = owner; u.x = x; u.y = y; u.face = face;
    int32_t life = number("unit", type, "LifeMax"), en = number("unit", type, "EnergyMax"), sh = number("unit", type, "ShieldsMax");
    u.prop[0] = life; u.prop[2] = life;
    u.prop[4] = cat.field("unit", type, "EnergyStart").empty() ? en : number("unit", type, "EnergyStart"); u.prop[6] = en;
    u.prop[8] = sh; u.prop[10] = sh;
    u.prop[20] = u.prop[41] = number("unit", type, "Speed");
    u.prop[23] = number("unit", type, "Radius", 0.375);
    u.prop[35] = number("unit", type, "LifeArmor");
    int id = keep(units, F_UNIT, u);
    if (battle) { battle->fresh(id); battle->innate(id); }
    if (onMade) onMade(id);
    return id;
}
void Host::killUnit(int n, int killer, bool remove, int how) {
    if (n <= 0 || n >= (int)units.size() || !units[n].alive) return;
    units[n].alive = false;
    units[n].removed = remove || how == 1;
    units[n].goneAt = now;
    units[n].prop[0] = 0;
    if (units[n].stand) { units[n].removed = true; return; }      // placeholders go without a word: nobody killed anything, no death to react to
    if (onGone) onGone(n, remove ? -1 : killer);
    Ctx x;
    x.unit = n; x.unit2 = killer; x.player = units[n].owner; x.death = true; x.how = how;
    fire(remove ? E_REMOVED : E_DIED, x, [&](const Reg &r) { return !r.unit || r.unit == n; });
}
bool Host::inside(int r, int32_t x, int32_t y) const {
    if (r <= 0 || r >= (int)regions.size()) return false;
    auto &g = regions[r];
    if (g.all) return true;
    bool in = false;
    for (auto &s : g.s) {
        bool h;
        if (s.circle) { double dx = fl(x - s.a), dy = fl(y - s.b), q = fl(s.c); h = dx * dx + dy * dy <= q * q; }
        else h = x >= s.a && y >= s.b && x <= s.c && y <= s.d;
        if (h) in = s.add;
    }
    return in;
}
bool Host::filterOk(int f, const Unit &u) const {
    if (f <= 0 || f >= (int)filters.size()) return true;
    const auto &q = filters[f];
    auto known = typeFlags.find(u.type);                    // what follows from the unit type is worked out once
    if (known == typeFlags.end()) {
    uint64_t have = 0;
    auto flag = [&](const char *c, bool on) { int b = C(c); if (on && b >= 0 && b < 64) have |= 1ull << b; };
    const std::string &ty = vm.cstr(u.type);
    flag("c_targetFilterMissile", cat.field("unit", ty, "FlagArray[Missile]") == "1" || cat.field("unit", ty, "Race") == "Missile");
    flag("c_targetFilterStructure", cat.field("unit", ty, "Attributes[Structure]") == "1");
    flag("c_targetFilterLight", cat.field("unit", ty, "Attributes[Light]") == "1");
    flag("c_targetFilterArmored", cat.field("unit", ty, "Attributes[Armored]") == "1");
    flag("c_targetFilterBiological", cat.field("unit", ty, "Attributes[Biological]") == "1");
    flag("c_targetFilterRobotic", cat.field("unit", ty, "Attributes[Robotic]") == "1" || cat.field("unit", ty, "Attributes[Mechanical]") == "1");
    flag("c_targetFilterMechanical", cat.field("unit", ty, "Attributes[Mechanical]") == "1");
    flag("c_targetFilterPsionic", cat.field("unit", ty, "Attributes[Psionic]") == "1");
    flag("c_targetFilterMassive", cat.field("unit", ty, "Attributes[Massive]") == "1");
    flag("c_targetFilterHeroic", cat.field("unit", ty, "Attributes[Heroic]") == "1");
    flag("c_targetFilterAir", cat.field("unit", ty, "PlaneArray[Air]") == "1");
    flag("c_targetFilterGround", cat.field("unit", ty, "PlaneArray[Ground]") == "1");
    flag("c_targetFilterWorker", cat.field("unit", ty, "FlagArray[Worker]") == "1");
    flag("c_targetFilterInvulnerable", cat.field("unit", ty, "FlagArray[Invulnerable]") == "1");
    known = typeFlags.emplace(u.type, have).first;
    }
    static const int dead = C("c_targetFilterDead"), hidden = C("c_targetFilterHidden"), inv = C("c_targetFilterInvulnerable");
    uint64_t have = known->second | (u.alive ? 0 : 1ull << dead) | (u.stateOn.count(10) ? 1ull << hidden : 0) | (u.stateOn.count(8) ? 1ull << inv : 0);
    uint64_t req = (uint32_t)q[0] | (uint64_t)(uint32_t)q[1] << 32, ex = (uint32_t)q[2] | (uint64_t)(uint32_t)q[3] << 32;
    return (have & req) == req && !(have & ex);
}
void Host::setProp(int c, int p, int g, int32_t v) {
    if (c <= 0 || c >= (int)controls.size() || p < 0 || p >= NPROP) return;
    uint32_t m = g > 0 && g < (int)pgroups.size() ? pgroups[g] : 0;
    auto &o = controls[c];
    if ((m & 0x7FFE) == 0x7FFE) { o.v[p] = v; for (int i = 0; i < NPL; i++) o.own.erase(i << 8 | p); return; }
    for (int i = 0; i < NPL; i++) if (m >> i & 1) o.own[i << 8 | p] = v;
}

// ---------------------------------------------------------------- looks
int Host::actorOf(int u) {
    if (u <= 0 || u >= (int)units.size()) return 0;
    auto i = mainActor.find(u);
    if (i != mainActor.end() && actors[i->second].alive && actors[i->second].main == u) return i->second;
    Actor a;
    a.main = a.unit = a.scope = u; a.born = a.animAt = now;
    return mainActor[u] = keep(actors, F_ACTOR, a);
}
void Host::actorSend(int n, const std::string &msg) {
    if (n <= 0 || n >= (int)actors.size() || msg.empty()) return;
    Actor &a = actors[n];
    std::vector<std::string> w;
    std::string q;
    for (char c : msg + " ") if (c == ' ' || c == '{' || c == '}') { if (!q.empty()) w.push_back(q); q.clear(); } else q += c;
    if (w.empty()) return;
    const std::string &k = w[0];
    auto arg = [&](size_t i) { return i < w.size() ? w[i] : std::string(); };
    auto num = [&](size_t i, double d) { return i < w.size() ? atof(w[i].c_str()) : d; };
    auto three = [&](size_t i, float *o) { float v[3]; if (sscanf(arg(i).c_str(), "%f,%f,%f", v, v + 1, v + 2) != 3) return false; memcpy(o, v, sizeof v); return true; };
    float v[3];
    if (k == "SetScale" || k == "SetScaleAbsolute") { if (three(1, v)) a.size.go(v[0], num(2, 0), now); else if (w.size() > 1) a.size.go(num(1, 1), 0, now); }
    else if (k == "SetOpacity") a.opacity.go(num(1, 1), num(2, 0), now);
    else if (k == "SetTintColor" || k == "SetLocalTintColor") { if (three(1, v)) for (int i = 0; i < 3; i++) a.tint[i] = v[i] / 255 * (k == "SetTintColor" && w.size() > 2 ? (float)std::max(.05, num(2, 1)) : 1.f); }
    else if (k == "ClearTintColor") a.tint[0] = a.tint[1] = a.tint[2] = 1;
    else if (k == "SetVisibility") a.hidden = num(1, 1) == 0;
    else if (k == "SetHeight") a.h = num(1, 0);
    else if (k == "SetFacing") a.face = num(1, 0);
    else if (k == "SetPosition" || k == "SetPositionH") { double x, y, z = 0; if (sscanf(arg(1).c_str(), "%lf,%lf,%lf", &x, &y, &z) >= 2) { a.x = x; a.y = y; a.h = z; a.unit = a.main; } }
    else if (k == "SetTeamColor") { if (three(1, v)) a.rgb = 0x1000000 | (uint32_t)v[0] << 16 | (uint32_t)v[1] << 8 | (uint32_t)v[2]; }
    else if (k == "ModelSwap") { a.model = arg(1) + (w.size() > 2 ? "#" + arg(2) : ""); a.animAt = now; a.mute = false; }
    else if (k == "SetRotation") { if (three(1, v) && (v[0] || v[1])) a.face = atan2(v[1], v[0]) * 57.29577951; }
    else if (k == "AnimPlay" || k == "AnimBracketStart") { std::string s = k == "AnimPlay" ? arg(2) : arg(4).empty() ? arg(3) : arg(3); a.anim = s.substr(0, s.find(',')); for (auto &c : a.anim) c = (char)tolower((uint8_t)c); a.animAt = now; a.loop = k != "AnimPlay" || msg.find("NonLooping") == std::string::npos; }
    else if (k == "AnimClear" || (k == "AnimBracketClear")) a.anim.clear();
    else if ((k == "AnimBracketStop" && arg(1) == "BSD") || k == "Destroy") { if (!a.main) a.alive = false; }
}

// ---------------------------------------------------------------- bindings
#define N(name) vm.bind(#name, [this](gx::VM &v, gx::Thread &t, const int32_t *a) -> int32_t { (void)v; (void)t; (void)a;
#define E return 0; });
#define S(i) vm.cstr(a[i])
#define UOK(i) (a[i] > 0 && a[i] < (int)units.size())
#define GOK(i) (a[i] > 0 && a[i] < (int)groups.size())
#define DOK(i) (a[i] > 0 && a[i] < (int)dialogs.size())
#define COK(i) (a[i] > 0 && a[i] < (int)controls.size())
#define PM(i) (a[i] > 0 && a[i] < (int)pgroups.size() ? pgroups[a[i]] : 0)
#define PTOK(i) (a[i] > 0 && a[i] < (int)points.size())
#define ROK(i) (a[i] > 0 && a[i] < (int)regions.size())

static std::string fixedText(int32_t v, int prec) {
    char b[48];
    if (prec < 0) { snprintf(b, sizeof b, "%.4f", fl(v)); std::string s = b; while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); return s; }
    snprintf(b, sizeof b, "%.*f", prec, fl(v));
    return b;
}
static double dist(const Pt &a, const Pt &b) { return hypot(fl(a.x - b.x), fl(a.y - b.y)); }

void Host::bindAll() {
    // ---- numbers
    N(AbsI) return abs(a[0]); E  N(AbsF) return abs(a[0]); E
    N(MinI) return std::min(a[0], a[1]); E  N(MaxI) return std::max(a[0], a[1]); E
    N(MinF) return std::min(a[0], a[1]); E  N(MaxF) return std::max(a[0], a[1]); E
    N(ModI) return a[1] ? a[0] % a[1] : 0; E  N(ModF) return a[1] ? a[0] % a[1] : 0; E
    N(Floor) return a[0] & ~4095; E  N(Ceiling) return (a[0] + 4095) & ~4095; E
    N(FloorI) return a[0] >> 12; E  N(CeilingI) return (a[0] + 4095) >> 12; E
    N(RoundI) return (a[0] + 2048) >> 12; E  N(Pow2I) return (int)pow(2, fl(a[0])); E
    N(Sin) return fx(sin(fl(a[0]) * RAD)); E  N(Cos) return fx(cos(fl(a[0]) * RAD)); E
    N(IntToFixed) return a[0] * 4096; E  N(FixedToInt) return a[0] / 4096; E
    auto rnd = [this] { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; };
    vm.bind("RandomInt", [rnd](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return a[1] <= a[0] ? a[0] : a[0] + (int32_t)(rnd() % (uint32_t)(a[1] - a[0] + 1)); });
    vm.bind("RandomFixed", [rnd](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return a[1] <= a[0] ? a[0] : a[0] + (int32_t)(rnd() % (uint32_t)(a[1] - a[0] + 1)); });

    // ---- strings and text
    N(IntToString) return vm.str(std::to_string(a[0])); E  N(IntToText) return vm.str(std::to_string(a[0])); E
    N(FixedToString) return vm.str(fixedText(a[0], a[1])); E  N(FixedToText) return vm.str(fixedText(a[0], a[1])); E
    N(FixedToTextAdvanced) double x = fl(a[0]); std::string s = fixedText(a[1] == 1 ? fx(x * 100) : a[0], a[4]); return vm.str(a[1] == 1 ? s + "%" : s); E
    N(FormatNumber) std::string s = std::to_string(abs(a[0])); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ","); return vm.str(a[0] < 0 ? "-" + s : s); E
    N(StringToInt) return atoi(S(0).c_str()); E  N(StringToFixed) return fx(atof(S(0).c_str())); E
    N(StringToText) return a[0]; E  N(TextToString) return a[0]; E  N(StringLength) return (int)S(0).size(); E
    N(StringSub) const std::string &s = S(0); int b = std::max(1, a[1]), e = std::min((int)s.size(), a[2]);
        if (b == e) { int32_t &q = oneLetter[(uint8_t)s[b - 1]]; if (!q) q = vm.str(s.substr(b - 1, 1)); return q; }       // scripts cut texts letter by letter, millions of times
        return vm.str(b > e ? "" : s.substr(b - 1, e - b + 1)); E
    N(StringFind) size_t p = S(0).find(S(1)); return p == std::string::npos ? -1 : (int)p + 1; E
    N(StringContains) const std::string &s = S(0), &q = S(1); if (a[2] == 0) return s.compare(0, q.size(), q) == 0;
        if (a[2] == 1) return s.size() >= q.size() && !s.compare(s.size() - q.size(), q.size(), q); return s.find(q) != std::string::npos; E
    N(StringEqual) if (a[2]) return S(0) == S(1); std::string x = S(0), y = S(1); for (auto &c : x) c = (char)tolower((uint8_t)c); for (auto &c : y) c = (char)tolower((uint8_t)c); return x == y; E
    N(StringCompare) int r = S(0).compare(S(1)); return r < 0 ? -1 : r > 0; E
    N(StringCase) std::string s = S(0); for (auto &c : s) c = (char)(a[1] ? toupper((uint8_t)c) : tolower((uint8_t)c)); return vm.str(s); E
    N(StringReplace) std::string s = S(0); int b = std::max(1, a[2]), e = std::min((int)s.size(), a[3]); return vm.str(b > (int)s.size() ? s : s.substr(0, b - 1) + S(1) + s.substr(std::max(e, b - 1))); E
    N(StringReplaceWord) std::string s = S(0); const std::string &w = S(1), &r = S(2); if (w.empty()) return a[0]; int n = a[3] < 0 ? 1 << 30 : a[3];
        for (size_t p = 0; n-- > 0 && (p = s.find(w, p)) != std::string::npos; p += r.size()) s.replace(p, w.size(), r); return vm.str(s); E
    N(StringExternal) auto i = strings.find(S(0)); return vm.str(i == strings.end() ? "" : i->second); E
    N(TextExpressionSetToken) tokens[a[0]][S(1)] = a[2]; E
    N(TextExpressionAssemble) auto i = strings.find(S(0)); std::string s = i == strings.end() ? "" : i->second;
        for (auto &k : tokens[a[0]]) { std::string w = "~" + k.first + "~"; for (size_t p = 0; (p = s.find(w, p)) != std::string::npos; ) { s.replace(p, w.size(), vm.cstr(k.second)); p += vm.cstr(k.second).size(); } }
        return vm.str(s); E
    N(TextTimeFormat) char b[32]; snprintf(b, sizeof b, "%02d:%02d", a[1] / 60, a[1] % 60); return vm.str(b); E
    N(TextWithColor) char b[24]; snprintf(b, sizeof b, "<c val=\"%06X\">", a[1] > 0 && a[1] < (int)colors.size() ? colors[a[1]] >> 8 : 0xFFFFFF); return vm.str(b + S(0) + "</c>"); E
    N(Color) auto c = [&](int i) { return (uint32_t)std::min(255.0, std::max(0.0, fl(a[i]) * 2.55 + .5)); }; return colour(c(0) << 24 | c(1) << 16 | c(2) << 8 | 255); E
    N(ColorWithAlpha) auto c = [&](int i) { return (uint32_t)std::min(255.0, std::max(0.0, fl(a[i]) * 2.55 + .5)); }; return colour(c(0) << 24 | c(1) << 16 | c(2) << 8 | (255 - c(3))); E
    N(ColorFromIndex) static const uint32_t pal[] = {0xFFFFFFFF, 0xD23C32FF, 0x2E6FD8FF, 0x23B5A0FF, 0x7D3FC0FF, 0xE6C62EFF, 0xE67A1EFF, 0x3C9A3CFF, 0xE59AC8FF, 0x4B4FB8FF, 0x9AA3ADFF, 0x1F6B5CFF, 0x8A5A32FF, 0xA8D86AFF, 0x3A3F47FF, 0xC2478FFF};
        return colour(pal[a[0] & 15]); E
    N(ColorGetComponent) uint32_t c = a[0] > 0 && a[0] < (int)colors.size() ? colors[a[0]] : 0; int i = a[1] & 3; return fx(((c >> (24 - i * 8)) & 255) / 2.55); E
    N(Color255FromFixed) return (int)(fl(a[0]) * 2.55 + .5); E

    // ---- shared values
#define TABLE(T) N(DataTableSet##T) table[S(1)] = a[2]; E  N(DataTableGet##T) auto i = table.find(S(1)); return i == table.end() ? 0 : i->second; E
    TABLE(Int) TABLE(Fixed) TABLE(String) TABLE(Text) TABLE(Bool) TABLE(Unit) TABLE(Trigger) TABLE(Dialog)
#undef TABLE
    N(DataTableValueRemove) table.erase(S(1)); E
    N(DataTableInstanceSetInt) table[std::to_string(a[0]) + "/" + S(1)] = a[2]; E
    N(DataTableInstanceGetInt) auto i = table.find(std::to_string(a[0]) + "/" + S(1)); return i == table.end() ? 0 : i->second; E

    // ---- players
    N(PlayerGroupEmpty) return mask(0); E  N(PlayerGroupAll) return mask(0xFFFF); E
    N(PlayerGroupActive) return mask(((1u << players) - 1) << 1); E  N(PlayerGroupSingle) return mask(a[0] >= 0 && a[0] < NPL ? 1u << a[0] : 0); E
    N(GameAttributePlayersForTeam) return mask(a[0] >= 1 && a[0] <= players ? 1u << a[0] : 0); E
    N(PlayerGroupAdd) if (a[0] > 0 && a[1] >= 0 && a[1] < NPL) pgroups[a[0]] |= 1u << a[1]; E
    N(PlayerGroupRemove) if (a[0] > 0 && a[1] >= 0 && a[1] < NPL) pgroups[a[0]] &= ~(1u << a[1]); E
    N(PlayerGroupClear) if (a[0] > 0) pgroups[a[0]] = 0; E
    N(PlayerGroupHasPlayer) return a[1] >= 0 && a[1] < NPL && (PM(0) >> a[1] & 1); E
    N(PlayerGroupCount) int n = 0; for (uint32_t m = PM(0); m; m &= m - 1) n++; return n; E
    N(PlayerGroupNextPlayer) for (int i = a[1] + 1; i < NPL; i++) if (i >= 0 && (PM(0) >> i & 1)) return i; return -1; E
    N(PlayerGroupPlayer) int k = a[1]; for (int i = 0; i < NPL; i++) if ((PM(0) >> i & 1) && --k == 0) return i; return -1; E
    N(EngineOption) auto o = options.find("ai." + std::to_string(a[0]) + "." + S(1)); if (o == options.end()) o = options.find("ai." + S(1)); return o == options.end() ? a[2] : atoi(o->second.c_str()); E
    N(EngineWeight) auto o = weights.find(S(0)); return o == weights.end() ? a[1] : o->second; E
    N(EngineName) return a[0]; E
    N(EngineReport) reports.push_back(S(0)); E
    N(NetThink) return 0; E                                       // brain.cpp puts the real ones here
    N(NetTold) return 0; E
    N(NetHero) return 0; E
    N(NetPick) return 0; E
    N(EngineAs) if (cur) cur->c.player = a[0]; E
    N(PlayerType) return a[0] == human && !allComputers ? C("c_playerTypeUser") : a[0] >= 1 && a[0] <= players ? C("c_playerTypeComputer") : C("c_playerTypeNone"); E
    N(PlayerName) return vm.str(a[0] == human ? "玩家" : "电脑 " + std::to_string(a[0])); E
    N(PlayerHandle) return vm.str(a[0] == human ? playerId : ""); E
    N(PlayerGetColorIndex) return a[0]; E
    N(PlayerModifyPropertyInt) auto &x = players_[std::to_string(a[0]) + "/" + std::to_string(a[1])]; x = a[2] == 0 ? a[3] : a[2] == 1 ? x + a[3] : x - a[3]; E
    N(PlayerGetPropertyInt) return players_[std::to_string(a[0]) + "/" + std::to_string(a[1])]; E
    auto option = [this](const std::string &s) { size_t p = s.find(']'); auto i = options.find(p == std::string::npos ? s : s.substr(p + 1)); return vm.str(i == options.end() ? "" : i->second); };
    vm.bind("GameAttributeGameValue", [this, option](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return option(S(0)); });
    vm.bind("GameAttributePlayerValue", [this, option](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return option(S(0)); });
    N(GameIsTestMap) return options.count("testmap") && options.at("testmap") == "1"; E  N(GameGetMissionTime) return fx(now / 1000.0); E
    N(GameOver) if (a[0] == human) ended = 1 + a[1]; log.push_back("game over for player " + std::to_string(a[0]) + ", result " + std::to_string(a[1])); E
    N(InitialDateTimeGet) return 1; E  N(DateTimeToInt) return 1797379200; E

    // ---- triggers and time
    N(TriggerCreate) auto i = vm.funcId.find(S(0)); if (i == vm.funcId.end()) log.push_back("trigger function missing: " + S(0)); trigs.push_back({i == vm.funcId.end() ? -1 : i->second, true}); return (int)trigs.size() - 1; E
    N(TriggerEnable) if (a[0] > 0) trigs[a[0]].on = a[1]; E  N(TriggerIsEnabled) return a[0] > 0 && trigs[a[0]].on; E
    N(TriggerGetCurrent) return cur ? cur->c.trig : 0; E
    N(TriggerGetFunction) return a[0] > 0 && trigs[a[0]].fn >= 0 ? vm.str(vm.funcs[trigs[a[0]].fn].name) : 0; E
    N(TriggerExecute) Job *me = cur; Ctx c = me ? me->c : Ctx{}; int id = spawn(a[0], c); if (id && a[2] && me) { me->waitFor = id; t.yield = true; } E
    N(Wait) t.wake = now + std::max<int64_t>(62, (int64_t)(fl(a[0]) * 1000)); t.yield = true; E
    auto reg = [this](EvKind k, int trig) -> Reg & { Reg r; r.k = k; r.trig = trig; regs.push_back(r); return regs.back(); };
#define R(name, kind) vm.bind(#name, [this, reg](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { if (a[0] <= 0) return 0; Reg &r = reg(kind, a[0]); (void)r;
    R(TriggerAddEventMapInit, E_INIT) E
    R(TriggerAddEventTimePeriodic, E_PERIODIC) r.period = (int64_t)(fl(a[1]) * 1000); r.next = now + r.period; E
    R(TriggerAddEventGeneric, E_GENERIC) r.s = a[1]; E
    R(TriggerAddEventDialogControl, E_CONTROL) r.player = a[1]; r.a = a[2]; r.b = a[3]; E
    R(TriggerAddEventChatMessage, E_CHAT) r.player = a[1]; r.s = a[2]; r.a = a[3]; E
    R(TriggerAddEventKeyPressed, E_KEY) r.player = a[1]; r.a = a[2]; r.b = a[3]; E
    R(TriggerAddEventUnitCreated, E_CREATED) r.unit = a[1]; r.s = a[2]; E
    R(TriggerAddEventUnitDied, E_DIED) r.unit = a[1]; E
    R(TriggerAddEventUnitRemoved, E_REMOVED) r.unit = a[1]; E
    R(TriggerAddEventUnitSelected, E_SELECTED) r.unit = a[1]; r.player = a[2]; r.a = a[3]; E
    R(TriggerAddEventUnitBehaviorChange, E_BEHAVIOR) r.unit = a[1]; r.s = a[2]; r.a = a[3]; E
    R(TriggerAddEventUnitDamaged, E_DAMAGED) r.unit = a[1]; E
    R(TriggerAddEventUnitAbility, E_ABILITY) r.unit = a[1]; r.a = a[2]; E
    R(TriggerAddEventUnitOrder, E_ORDER) r.unit = a[1]; r.a = a[2]; E
    R(TriggerAddEventUnitRegion, E_REGION) r.unit = a[1]; r.a = a[2]; r.b = a[3]; E
    R(TriggerAddEventUnitCargo, E_CARGO) r.unit = a[1]; E
    R(TriggerAddEventUnitProperty, E_PROPERTY) r.unit = a[1]; E
    R(TriggerAddEventCameraMove, E_CAMERA) r.player = a[1]; E
    R(TriggerAddEventPlayerLeft, E_LEFT) r.player = a[1]; E
#undef R
    N(TriggerSendEvent) int32_t s = a[0]; Ctx c = cur ? cur->c : Ctx{}; c.player = -1; fire(E_GENERIC, c, [s](const Reg &r) { return r.s == s; }); E
    N(TriggerDebugOutput) if (log.size() < 5000) log.push_back("map: " + S(1)); E
    N(TimerCreate) timers.push_back({}); return (int)timers.size() - 1; E
    N(TimerStart) if (a[0] > 0) timers[a[0]].end = now + (int64_t)(fl(a[1]) * 1000); E
    N(TimerGetRemaining) return a[0] > 0 ? fx(std::max<int64_t>(0, timers[a[0]].end - now) / 1000.0) : 0; E
#define EV(name, field) N(name) return cur ? cur->c.field : 0; E
    EV(EventPlayer, player) EV(EventUnit, unit) EV(EventUnitCreatedUnit, unit2) EV(EventUnitCargo, unit2) EV(EventUnitDamageSourceUnit, unit2)
    EV(EventUnitDamageSourcePlayer, dmgPlayer) EV(EventUnitDamageEffect, effect) EV(EventUnitDamageAmount, amount) EV(EventUnitDamageAttempted, attempted)
    EV(EventUnitDamageDeathCheck, death) EV(EventUnitBehavior, behavior) EV(EventUnitOrder, order) EV(EventDialogControl, control)
    EV(EventChatMessage, chat) EV(EventKeyPressed, key) EV(EventKeyAlt, alt) EV(EventKeyControl, ctrl)
#undef EV

    // ---- points and regions
    N(Point) return point(a[0], a[1]); E  N(PointFromId) auto i = pointIds.find(a[0]); return i == pointIds.end() ? 0 : i->second; E
    N(PointGetX) return PTOK(0) ? points[a[0]].x : 0; E  N(PointGetY) return PTOK(0) ? points[a[0]].y : 0; E
    N(PointGetFacing) return PTOK(0) ? points[a[0]].face : 0; E  N(PointSetFacing) if (PTOK(0)) points[a[0]].face = a[1]; E
    N(PointGetHeight) return PTOK(0) ? points[a[0]].h : 0; E  N(PointSetHeight) if (PTOK(0)) points[a[0]].h = a[1]; E
    N(PointSet) if (PTOK(0) && PTOK(1)) points[a[0]] = points[a[1]]; E
    N(PointWithOffset) return PTOK(0) ? point(points[a[0]].x + a[1], points[a[0]].y + a[2]) : 0; E
    N(PointWithOffsetPolar) if (!PTOK(0)) return 0; double d = fl(a[1]), g = fl(a[2]) * RAD; return point(points[a[0]].x + fx(d * cos(g)), points[a[0]].y + fx(d * sin(g))); E
    N(MidPoint) return PTOK(0) && PTOK(1) ? point((points[a[0]].x + points[a[1]].x) / 2, (points[a[0]].y + points[a[1]].y) / 2) : 0; E
    N(DistanceBetweenPoints) return PTOK(0) && PTOK(1) ? fx(dist(points[a[0]], points[a[1]])) : 0; E
    N(AngleBetweenPoints) if (!PTOK(0) || !PTOK(1)) return 0; double g = atan2(fl(points[a[1]].y - points[a[0]].y), fl(points[a[1]].x - points[a[0]].x)) / RAD; return fx(g < 0 ? g + 360 : g); E
    N(RegionFromId) auto i = regionIds.find(a[0]); return i == regionIds.end() ? 0 : i->second; E
    N(RegionEntireMap) Rgn r; r.all = true; r.s.push_back({true, false, 0, 0, mapW * 4096, mapH * 4096}); return keep(regions, F_REGION, r); E
    N(RegionRect) Rgn r; r.s.push_back({true, false, a[0], a[1], a[2], a[3]}); return keep(regions, F_REGION, r); E
    N(RegionCircle) if (!PTOK(0)) return 0; Rgn r; r.s.push_back({true, true, points[a[0]].x, points[a[0]].y, a[1], 0}); return keep(regions, F_REGION, r); E
    N(RegionContainsPoint) return PTOK(1) && inside(a[0], points[a[1]].x, points[a[1]].y); E
    auto bounds = [this](int r, int which) -> int32_t {
        if (r <= 0 || r >= (int)regions.size() || regions[r].s.empty()) return 0;
        int32_t x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
        for (auto &s : regions[r].s) if (s.add) { if (s.circle) { x0 = std::min(x0, s.a - s.c); y0 = std::min(y0, s.b - s.c); x1 = std::max(x1, s.a + s.c); y1 = std::max(y1, s.b + s.c); } else { x0 = std::min(x0, s.a); y0 = std::min(y0, s.b); x1 = std::max(x1, s.c); y1 = std::max(y1, s.d); } }
        return which == 0 ? point(x0, y0) : which == 1 ? point(x1, y1) : point(x0 / 2 + x1 / 2, y0 / 2 + y1 / 2);
    };
    vm.bind("RegionGetBoundsMin", [bounds](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return bounds(a[0], 0); });
    vm.bind("RegionGetBoundsMax", [bounds](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return bounds(a[0], 1); });
    vm.bind("RegionGetCenter", [bounds](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return bounds(a[0], 2); });

    // ---- saved values
    N(BankLoad) Bank b; b.name = S(0); b.player = a[1];
        if (!bankDir.empty()) { std::ifstream f(bankDir + "/" + b.name + "." + std::to_string(a[1]) + ".txt"); std::string l; while (std::getline(f, l)) { size_t q = l.find('='); if (q != std::string::npos) b.v[l.substr(0, q)] = l.substr(q + 1); } }
        banks.push_back(b); return lastBank = (int)banks.size() - 1; E
    N(BankLastCreated) return lastBank; E
    N(BankSave) if (a[0] <= 0 || bankDir.empty()) return 0; auto &b = banks[a[0]]; std::ofstream f(bankDir + "/" + b.name + "." + std::to_string(b.player) + ".txt"); for (auto &k : b.v) f << k.first << '=' << k.second << '\n'; E
#define BV banks[a[0] > 0 && a[0] < (int)banks.size() ? a[0] : 0].v[S(1) + "/" + S(2)]
    N(BankValueGetAsInt) return atoi(BV.c_str()); E  N(BankValueGetAsFixed) return fx(atof(BV.c_str())); E  N(BankValueGetAsFlag) return BV == "1"; E
    N(BankValueSetFromInt) BV = std::to_string(a[3]); E  N(BankValueSetFromFixed) BV = fixedText(a[3], -1); E  N(BankValueSetFromFlag) BV = a[3] ? "1" : "0"; E
    N(BankValueSetFromString) BV = S(3); E  N(BankValueSetFromText) BV = S(3); E
#undef BV

    // ---- data tables
    N(CatalogEntryCount) auto k = catalogName.find(a[0]); return k == catalogName.end() ? 0 : (int)cat.ids(k->second).size(); E
    N(CatalogEntryGet) auto k = catalogName.find(a[0]); if (k == catalogName.end()) return 0; auto &l = cat.ids(k->second); return a[1] >= 1 && a[1] <= (int)l.size() ? vm.str(l[a[1] - 1]) : 0; E
    N(CatalogEntryIsValid) auto k = catalogName.find(a[0]); return k != catalogName.end() && cat.find(k->second, S(1)); E
    N(CatalogFieldValueGet) return vm.str(fieldOf(a[0], S(1), S(2), a[3])); E
    N(CatalogFieldValueCount) auto k = catalogName.find(a[0]); return k == catalogName.end() ? 0 : cat.count(k->second, S(1), S(2)); E
    N(CatalogFieldValueSet) override_[std::to_string(a[0]) + "|" + S(1) + "|" + S(2) + "|" + std::to_string(a[3])] = S(4); return 1; E

    N(TriggerActiveCount) int n = 0; for (auto &j : jobs) n += j.second && j.second->c.trig == a[0]; return n; E

    // ---- dialogs
    N(DialogCreate) Dialog d; d.w = a[0]; d.h = a[1]; d.anchor = a[2]; d.x = a[3]; d.y = a[4]; return lastDialog = keep(dialogs, F_DIALOG, d); E
    N(DialogLastCreated) return lastDialog; E
    N(DialogDestroy) if (!DOK(0)) return 0; dialogs[a[0]].alive = false; for (int c : dialogs[a[0]].ctl) controls[c].alive = false; E
    N(DialogSetVisible) if (DOK(0)) { uint32_t m = PM(1); dialogs[a[0]].vis = a[2] ? dialogs[a[0]].vis | m : dialogs[a[0]].vis & ~m; } E
    N(DialogIsVisible) return DOK(0) && dialogs[a[0]].alive && a[1] >= 0 && (dialogs[a[0]].vis >> (a[1] & 31) & 1); E
    N(DialogSetSize) if (DOK(0)) { dialogs[a[0]].w = a[1]; dialogs[a[0]].h = a[2]; } E
    N(DialogGetWidth) return DOK(0) ? dialogs[a[0]].w : 0; E
    N(DialogSetPosition) if (DOK(0)) { auto &d = dialogs[a[0]]; d.anchor = a[1]; d.x = a[2]; d.y = a[3]; d.rel = 0; d.unit = 0; } E
    N(DialogSetPositionRelative) if (DOK(0)) { auto &d = dialogs[a[0]]; d.anchor = a[1]; d.rel = a[2]; d.relAnchor = a[3]; d.x = a[4]; d.y = a[5]; d.unit = 0; } E
    N(DialogSetPositionRelativeToUnitWithAnchor) if (DOK(0)) { auto &d = dialogs[a[0]]; d.unit = a[1]; d.attach = S(2); d.anchor = a[3]; d.x = a[4]; d.y = a[5]; } E
    N(DialogSetRenderPriority) if (DOK(0)) dialogs[a[0]].prio = a[1]; E
    N(DialogSetFullscreen) if (DOK(0)) dialogs[a[0]].full = a[1]; E
    N(DialogSetImageVisible) if (DOK(0)) dialogs[a[0]].image = a[1]; E
    N(DialogSetTransparency) if (DOK(0)) dialogs[a[0]].alpha = a[1]; E
    auto make = [this](int dialog, int parent, int type) -> int {
        Control c;
        c.type = type; c.parent = parent; c.dialog = parent ? controls[parent].dialog : dialog;
        c.v[13] = 1; c.v[12] = 1;
        int id = keep(controls, F_CONTROL, c);
        if (c.dialog > 0 && c.dialog < (int)dialogs.size()) dialogs[c.dialog].ctl.push_back(id);
        return lastControl = id;
    };
#define MK(name, body) vm.bind(#name, [this, make](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { body });
    MK(DialogControlCreate, return DOK(0) ? make(a[0], 0, a[1]) : 0;)
    MK(DialogControlCreateFromTemplate, return DOK(0) ? make(a[0], 0, a[1]) : 0;)
    MK(DialogControlCreateInPanel, return COK(0) ? make(0, a[0], a[1]) : 0;)
    MK(DialogControlCreateInPanelFromTemplate, return COK(0) ? make(0, a[0], a[1]) : 0;)
    MK(DialogControlHookup, if (!COK(0)) return 0; int c = make(0, a[0], a[1]); controls[c].hook = S(2); return c;)
    MK(DialogControlHookupStandard, int c = make(0, 0, a[0]); controls[c].hook = S(1); return c;)
#undef MK
    N(DialogControlLastCreated) return lastControl; E
    N(DialogControlGetDialog) return COK(0) ? controls[a[0]].dialog : 0; E  N(DialogControlGetType) return COK(0) ? controls[a[0]].type : 0; E       // the map asks both before it listens to a click
    N(DialogControlIsEnabled) return COK(0) && prop(a[0], 13, std::max(0, a[1])); E
    N(DialogControlDestroy) if (COK(0)) controls[a[0]].alive = false; E
    N(DialogControlDestroyAll) if (DOK(0)) for (int c : dialogs[a[0]].ctl) controls[c].alive = false; E
    N(DialogControlSetVisible) if (COK(0)) { uint32_t m = PM(1); controls[a[0]].vis = a[2] ? controls[a[0]].vis | m : controls[a[0]].vis & ~m; } E
    N(DialogControlIsVisible) return COK(0) && a[1] >= 0 && (controls[a[0]].vis >> (a[1] & 31) & 1); E
    N(DialogControlSetSize) setProp(a[0], 14, a[1], a[2]); setProp(a[0], 15, a[1], a[3]); E
    N(DialogControlSetPosition) setProp(a[0], 16, a[1], a[2]); setProp(a[0], 19, a[1], a[3]); setProp(a[0], 20, a[1], a[4]); setProp(a[0], 17, a[1], 0); E
    N(DialogControlSetFullDialog) setProp(a[0], 27, a[1], a[2]); E
    N(DialogControlSetPropertyAsText) setProp(a[0], a[1], a[2], a[3]); E  N(DialogControlSetPropertyAsString) setProp(a[0], a[1], a[2], a[3]); E
    N(DialogControlSetPropertyAsInt) setProp(a[0], a[1], a[2], a[3]); E  N(DialogControlSetPropertyAsBool) setProp(a[0], a[1], a[2], a[3]); E
    N(DialogControlSetPropertyAsFixed) setProp(a[0], a[1], a[2], a[3]); E
    N(DialogControlSetPropertyAsColor) setProp(a[0], a[1], a[2], a[3] > 0 && a[3] < (int)colors.size() ? (int32_t)colors[a[3]] : -1); E
    N(DialogControlSetPropertyAsControl) setProp(a[0], a[1], a[2], a[3]); E  N(DialogControlSetPropertyAsUnit) setProp(a[0], a[1], a[2], a[3]); E
    N(DialogControlGetPropertyAsText) return COK(0) && a[1] >= 0 && a[1] < NPROP ? prop(a[0], a[1], std::max(0, a[2])) : 0; E
    N(DialogControlGetWidth) return COK(0) ? prop(a[0], 14, a[1]) : 0; E  N(DialogControlGetHeight) return COK(0) ? prop(a[0], 15, a[1]) : 0; E
    N(DialogControlGetAnchor) return COK(0) ? prop(a[0], 16, a[1]) : 0; E
    N(DialogControlGetOffsetX) return COK(0) ? prop(a[0], 19, a[1]) : 0; E  N(DialogControlGetOffsetY) return COK(0) ? prop(a[0], 20, a[1]) : 0; E
    N(DialogControlAddItem) if (COK(0) && (PM(1) >> human & 1)) controls[a[0]].items.push_back(a[2]); E
    N(DialogControlRemoveAllItems) if (COK(0) && (PM(1) >> human & 1)) controls[a[0]].items.clear(); E
    N(DialogControlGetItemCount) return COK(0) ? (int)controls[a[0]].items.size() : 0; E
    N(DialogControlSelectItem) setProp(a[0], 23, a[1], a[2]); E  N(DialogControlGetSelectedItem) return COK(0) ? prop(a[0], 23, a[1]) : 0; E
    N(DialogControlFadeTransparency) if (!COK(0) || !(PM(1) >> human & 1)) return 0; auto &c = controls[a[0]]; c.stFrom = c.st1 > now ? c.stFrom + (c.seeThrough - c.stFrom) * (now - c.st0) / (c.st1 - c.st0) : c.seeThrough; c.seeThrough = (float)fl(a[3]); c.st0 = now; c.st1 = now + (int64_t)(fl(a[2]) * 1000); E  N(DialogControlSendAnimationEvent) E
    N(UIDisplayMessage) if ((PM(0) >> human & 1) && log.size() < 5000) { log.push_back("message: " + S(2)); if (onMessage) onMessage(S(2)); } if ((PM(0) >> human & 1) && a[1] != C("c_messageAreaDebug") && a[1] != C("c_messageAreaCheat")) { msgs.push_back({now, a[1], S(2)}); if (msgs.size() > 40) msgs.erase(msgs.begin()); } E
    N(UIClearMessages) if (PM(0) >> human & 1) msgs.erase(std::remove_if(msgs.begin(), msgs.end(), [&](const Msg &m) { return !a[1] || m.area == a[1]; }), msgs.end()); E
    N(UISetFrameVisible) if ((PM(0) >> human & 1) && a[1] >= 0 && a[1] < 64) frames = a[2] ? frames | 1ull << a[1] : frames & ~(1ull << a[1]); E
    N(UISetWorldVisible) if (PM(0) >> human & 1) worldShown = a[1] != 0; E
    N(CinematicFade) fadeFrom = a[0] ? 1 : 0; fadeTo = a[0] ? 0 : 1; fade = fadeFrom; fade0 = now; fade1 = now + (int64_t)(fl(a[1]) * 1000); if (a[5]) { t.wake = std::max(now + 1, fade1); t.yield = true; } E
    N(TextTagCreate) Tag g; g.text = a[0]; if (PTOK(2)) { g.x = points[a[2]].x; g.y = points[a[2]].y; } g.h = a[3]; return lastTag = keep(tags, F_TAG, g); E
    N(TextTagLastCreated) return lastTag; E
    N(TextTagSetText) if (a[0] > 0) tags[a[0]].text = a[1]; E  N(TextTagDestroy) if (a[0] > 0) tags[a[0]].alive = false; E
    N(TextTagAttachToUnit) if (a[0] > 0) { tags[a[0]].unit = a[1]; tags[a[0]].h = a[2]; } E
    // ---- sound: played where the player stands, so only what they can hear is passed on
    auto sound = [this](Cue c, int32_t link, uint32_t who) { if (!(who >> human & 1) || cues.size() > 400) return 0; c.id = vm.cstr(link); c.handle = ++lastSound; cues.push_back(c); return 0; };
    N(SoundLink) return a[1] < 0 ? a[0] : vm.str(S(0) + "#" + std::to_string(a[1])); E
    vm.bind("SoundPlayForPlayer", [this, sound](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { Cue c; c.vol = (float)fl(a[3]) / 100; return sound(c, a[0], PM(2)); });
    vm.bind("SoundPlayAtPointForPlayer", [this, sound](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { Cue c; c.vol = (float)fl(a[5]) / 100; if (PTOK(3)) { c.at = true; c.x = (float)fl(points[a[3]].x); c.y = (float)fl(points[a[3]].y); } return sound(c, a[0], PM(2)); });
    vm.bind("SoundPlayOnUnitForPlayer", [this, sound](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { Cue c; c.vol = (float)fl(a[5]) / 100; if (UOK(3)) { c.at = true; c.x = (float)fl(units[a[3]].x); c.y = (float)fl(units[a[3]].y); } return sound(c, a[0], PM(2)); });
    N(SoundLastPlayed) return lastSound; E
    N(SoundStop) Cue c; c.k = Cue::STOP; c.handle = a[0]; cues.push_back(c); E
    N(SoundChannelMute) if (!(PM(0) >> human & 1)) return 0; static const char *const names[] = {"c_soundCategoryAlert", "c_soundCategoryAmbience", "c_soundCategoryBirth", "c_soundCategoryBuildingLoop", "c_soundCategoryCombat", "c_soundCategoryDeath", "c_soundCategoryDialogue", "c_soundCategoryDoodad", "c_soundCategoryMission", "c_soundCategoryMovement", "c_soundCategoryMovie", "c_soundCategoryMusic", "c_soundCategoryReadySound", "c_soundCategorySpell", "c_soundCategoryUI", "c_soundCategoryVoice"};
        for (auto n : names) if (C(n) == a[1]) { Cue c; c.k = a[2] ? Cue::MUTE : Cue::UNMUTE; c.id = n + 15; cues.push_back(c); } E
    N(SoundtrackPlay) if (PM(0) >> human & 1) { Cue c; c.k = Cue::MUSIC; c.id = S(2); cues.push_back(c); } E
    N(SoundtrackStop) if (PM(0) >> human & 1) { Cue c; c.k = Cue::QUIET; cues.push_back(c); } E

    // ---- looks: models the script puts up, and what it does to the looks of units. A scope is a unit, or minus the actor it came from.
    N(ActorScopeFromUnit) return UOK(0) ? a[0] : 0; E
    N(ActorScopeFromActor) if (a[0] <= 0 || a[0] >= (int)actors.size()) return 0; return actors[a[0]].scope > 0 ? actors[a[0]].scope : -a[0]; E
    N(ActorFromScope) if (a[0] < 0) return -a[0]; return S(1) == "::Main" ? actorOf(a[0]) : 0; E
    N(ActorFrom) return S(0) == "::LastCreated" ? lastActor : 0; E
    N(ActorFromActor) return a[0]; E  N(ActorFromPortrait) return 0; E
    N(ActorCreate)
        Actor x;
        x.name = S(1); x.scope = a[0]; x.unit = a[0] > 0 && a[0] < (int)units.size() ? a[0] : 0; x.born = x.animAt = now;
        if (x.unit) { x.x = fl(units[x.unit].x); x.y = fl(units[x.unit].y); }
        if (x.name == "SiteHosted") { site[a[0]] = S(2); return lastActor = keep(actors, F_ACTOR, x); }
        if (x.name == "ModelHosted" || x.name == "ModelHostedInheritVisibility" || x.name == "TriggerModel") x.model = S(2);
        if (x.unit && site.count(a[0])) { x.spot = site[a[0]]; site.erase(a[0]); }
        return lastActor = keep(actors, F_ACTOR, x); E
    N(ActorSend) actorSend(a[0], S(1)); E  N(ActorSendTo) E
    N(ActorScopeKill) for (size_t i = 1; i < actors.size(); i++) if (actors[i].alive && !actors[i].main && ((a[0] > 0 && actors[i].scope == a[0]) || (a[0] < 0 && (int)i == -a[0]))) actors[i].alive = false; E
    N(ActorScopeSend) if (a[0] > 0) actorSend(actorOf(a[0]), S(1)); else actorSend(-a[0], S(1)); E
    N(ActorRegionCreate) Actor x; x.name = S(1); return lastActor = keep(actors, F_ACTOR, x); E  N(ActorRegionSend) E  N(ActorWorldParticleFXDestroy) E

    N(PortraitCreate) return ++lastPortrait; E  N(PortraitLastCreated) return lastPortrait; E

    // ---- camera
    auto defCam = [this] { std::array<int32_t, 16> c{}; c[0] = fx(27.8); c[1] = fx(.1); c[2] = fx(600); c[3] = fx(75); c[4] = fx(34); c[5] = fx(56); c[6] = fx(90); c[14] = mapW * 2048; c[15] = mapH * 2048; return c; };
    for (int i = 0; i < 14; i++) { view.par[i].v = view.par[i].to = fl(defCam()[i]); }
    view.x.v = view.x.to = mapW / 2.0; view.y.v = view.y.to = mapH / 2.0;
    vm.bind("CameraInfoDefault", [this, defCam](gx::VM &, gx::Thread &, const int32_t *) -> int32_t { return keep(cams, F_CAM, defCam()); });
    N(CameraInfoSetTarget) if (a[0] > 0 && PTOK(1)) { cams[a[0]][14] = points[a[1]].x; cams[a[0]][15] = points[a[1]].y; } E
    auto pan = [this](double x, double y, double sec) { if (view.bounded) { x = std::min(std::max(x, view.b[0]), view.b[2]); y = std::min(std::max(y, view.b[1]), view.b[3]); } view.x.go(x, sec, now); view.y.go(y, sec, now); };
    vm.bind("CameraPan", [this, pan](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t {                 // player, point, seconds, speed, easing, "smart": leave small moves alone
        if (a[0] != human || !PTOK(1)) return 0;
        double x = fl(points[a[1]].x), y = fl(points[a[1]].y), d = hypot(x - view.x.v, y - view.y.v), sec = fl(a[2]);
        if (a[5] && d < 8) return 0;
        if (a[3] > 0) sec = d / fl(a[3]);
        pan(x, y, a[5] && d > 56 ? 0 : sec);
        return 0;
    });
    vm.bind("CameraApplyInfo", [this, pan](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t {
        if (a[0] != human || a[1] <= 0 || a[1] >= (int)cams.size()) return 0;
        for (int i = 0; i < 9; i++) view.par[i].go(fl(cams[a[1]][i]), fl(a[2]), now);
        if (a[5]) pan(fl(cams[a[1]][14]), fl(cams[a[1]][15]), fl(a[2]));
        return 0;
    });
    N(CameraSetValue) if (a[0] == human && a[1] >= 0 && a[1] < 14) { auto &g = view.par[a[1]]; double sec = fl(a[3]); if (a[4] > 0 && sec <= 0) sec = fabs(fl(a[2]) - g.v) / fl(a[4]); g.go(fl(a[2]), sec, now); } E
    N(GameSetLighting) light = S(0); E
    N(RegionPlayableMapSet) if (!ROK(0)) return 0; auto &r = regions[a[0]]; view.bounded = !r.all && !r.s.empty(); if (view.bounded) { view.b[0] = fl(r.s[0].a); view.b[1] = fl(r.s[0].b); view.b[2] = fl(r.s[0].c); view.b[3] = fl(r.s[0].d); } E
    N(CameraLockInput) if (a[0] == human) view.locked = a[1]; E
    N(CameraSetBounds) if (!(PM(0) >> human & 1) || !ROK(1)) return 0; auto &r = regions[a[1]]; if (r.all || r.s.empty()) { view.bounded = false; return 0; }
        view.bounded = true; view.b[0] = fl(r.s[0].a); view.b[1] = fl(r.s[0].b); view.b[2] = fl(r.s[0].c); view.b[3] = fl(r.s[0].d); E
    N(CameraInfoSetValue) if (a[0] > 0) cams[a[0]][a[1] & 15] = a[2]; E  N(CameraInfoGetValue) return a[0] > 0 ? cams[a[0]][a[1] & 15] : 0; E
    N(CameraGetTarget) return point(fx(view.x.v), fx(view.y.v)); E  N(CameraInfoGetTarget) return a[0] > 0 ? point(cams[a[0]][14], cams[a[0]][15]) : 0; E
    N(CameraGetDistance) return fx(view.par[4].v); E  N(CameraGetPitch) return fx(view.par[5].v); E  N(CameraGetYaw) return fx(view.par[6].v); E

    // ---- units
    N(UnitCreate)
        std::vector<int> g;
        if (!PTOK(4)) return lastGroup = group(g);
        Pt p = points[a[4]];
        std::string ty = S(1);
        if (ty.empty()) return lastGroup = group(g);
        int owner = a[3], face = a[5];
        for (int i = 0, n = std::min(a[0], 200); i < n; i++) { g.push_back(lastUnit = makeUnit(ty, owner, p.x, p.y, face)); if (battle && !(a[2] & 2)) battle->place(lastUnit); }
        int id = lastGroup = group(g), last = lastUnit;
        for (int u : g) { Ctx c; c.player = owner; c.unit = u; c.unit2 = u; fire(E_CREATED, c, [&](const Reg &r) { return !r.unit && vm.cstr(r.s).empty(); }); }
        lastGroup = id; lastUnit = last;
        return id; E
    N(UnitLastCreated) return lastUnit; E  N(UnitLastCreatedGroup) return lastGroup; E
    N(UnitFromId) auto i = unitIds.find(a[0]); return i == unitIds.end() ? 0 : i->second; E
    N(UnitGetType) return UOK(0) ? units[a[0]].type : 0; E  N(UnitGetOwner) return UOK(0) ? units[a[0]].owner : -1; E
    N(UnitGetPosition) return UOK(0) ? point(units[a[0]].x, units[a[0]].y) : 0; E
    N(UnitGetFacing) return UOK(0) ? units[a[0]].face : 0; E  N(UnitGetHeight) return UOK(0) ? units[a[0]].h : 0; E
    N(UnitIsAlive) return UOK(0) && units[a[0]].alive; E
    N(UnitKill) killUnit(a[0], 0, false); E  N(UnitRemove) killUnit(a[0], 0, true); E
    N(UnitRevive) if (UOK(0)) { units[a[0]].alive = true; units[a[0]].prop[0] = units[a[0]].prop[2]; } E
    N(UnitSetPosition) if (UOK(0) && PTOK(1)) { units[a[0]].x = points[a[1]].x; units[a[0]].y = points[a[1]].y; } E
    N(UnitSetFacing) if (UOK(0)) units[a[0]].face = a[1]; E  N(UnitSetHeight) if (UOK(0)) units[a[0]].h = a[1]; E
    N(UnitSetOwner) if (UOK(0)) units[a[0]].owner = a[1]; E  N(UnitSetTeamColorIndex) if (UOK(0)) units[a[0]].color = a[1]; E
    N(UnitGetName) return UOK(0) ? unitName(vm.cstr(units[a[0]].type)) : 0; E  N(UnitTypeGetName) return unitName(S(0)); E
    N(UnitTypeFromString) return a[0]; E
    N(UnitTypeTestAttribute) auto i = attrName.find(a[1]); return i != attrName.end() && cat.field("unit", S(0), "Attributes[" + i->second + "]") == "1"; E
    N(UnitTypeGetCost) return a[1] == 4 ? (number("unit", S(0), "CostResource[Minerals]") + number("unit", S(0), "CostResource[Vespene]")) / 4096 : number("unit", S(0), a[1] ? "CostResource[Vespene]" : "CostResource[Minerals]") / 4096; E
    N(UnitTypeGetProperty) static const char *f[47] = {"LifeMax", "", "LifeMax", "LifeRegenRate", "EnergyMax", "", "EnergyMax", "EnergyRegenRate", "ShieldsMax", "", "ShieldsMax", "ShieldRegenRate"};
        int p = a[1]; if (p >= 0 && p < 12 && *f[p]) return number("unit", S(0), f[p]); if (p == 20) return number("unit", S(0), "Speed"); if (p == 23) return number("unit", S(0), "Radius", 0.375); if (p == 35) return number("unit", S(0), "LifeArmor");
        if (p == 17) return number("unit", S(0), "LifeMax") + number("unit", S(0), "ShieldsMax"); return 0; E
    N(UnitGetPropertyFixed) if (!UOK(0) || a[1] < 0 || a[1] > 46) return 0; auto &u = units[a[0]]; auto pc = [](int32_t x, int32_t m) { return m ? (int32_t)((int64_t)x * 100 * 4096 / m) : 0; };
        switch (a[1]) { case 1: return pc(u.prop[0], u.prop[2]); case 5: return pc(u.prop[4], u.prop[6]); case 9: return pc(u.prop[8], u.prop[10]); case 15: return u.prop[0] + u.prop[8]; case 16: return pc(u.prop[0] + u.prop[8], u.prop[2] + u.prop[10]); case 17: return u.prop[2] + u.prop[10]; default: return u.prop[a[1]]; } E
    N(UnitSetPropertyFixed) if (!UOK(0) || a[1] < 0 || a[1] > 46) return 0; auto &u = units[a[0]]; auto of = [](int32_t p, int32_t m) { return (int32_t)((int64_t)p * m / 409600); };
        switch (a[1]) { case 0: u.prop[0] = std::min(a[2], u.prop[2]); break; case 1: u.prop[0] = of(a[2], u.prop[2]); break; case 5: u.prop[4] = of(a[2], u.prop[6]); break; case 9: u.prop[8] = of(a[2], u.prop[10]); break; default: u.prop[a[1]] = a[2]; } E
    N(UnitGetCustomValue) if (!UOK(0)) return 0; auto &m = units[a[0]].custom; auto i = m.find(a[1]); return i == m.end() ? 0 : i->second; E
    N(UnitSetCustomValue) if (UOK(0)) units[a[0]].custom[a[1]] = a[2]; E
    N(UnitSetState) if (UOK(0)) { auto &u = units[a[0]]; (a[2] ? u.stateOn : u.stateOff).insert(a[1]); (a[2] ? u.stateOff : u.stateOn).erase(a[1]); } E
    N(UnitTestState) if (!UOK(0)) return 0; auto &u = units[a[0]]; if (a[1] == 22) return !u.alive; if (a[1] == 14) return u.in != 0; if (a[1] == 15) return !battle || battle->st(a[0]).q.empty(); if (u.stateOff.count(a[1])) return 0; if (u.stateOn.count(a[1])) return 1; return a[1] == 17 || a[1] == 18 || a[1] == 19; E
    N(UnitFilter) return keep(filters, F_FILTER, {a[0], a[1], a[2], a[3]}); E
    N(UnitFilterMatch) return UOK(0) && filterOk(a[2], units[a[0]]); E
    auto change = [this](int u, int32_t b, int count, int kind) {
        Ctx c; c.unit = u; c.player = units[u].owner; c.behavior = b; c.amount = count;
        fire(E_BEHAVIOR, c, [&](const Reg &r) { return (!r.unit || r.unit == u) && (!r.s || vm.cstr(r.s).empty() || r.s == b) && (r.a == -1 || r.a == kind); });
    };
    auto addB = [this, change](int u, int32_t b, int n) {
        if (u <= 0 || u >= (int)units.size() || n <= 0) return;
        int top = atoi(cat.field("behavior", vm.cstr(b), "MaxStackCount").c_str()), had = units[u].beh[b];
        units[u].beh[b] = std::min(top > 0 ? top : 1, had + n);
        change(u, b, n, had ? 3 : 0);
    };
    vm.bind("UnitBehaviorAdd", [addB](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { addB(a[0], a[1], a[3]); return 0; });
    vm.bind("UnitBehaviorAddPlayer", [addB](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { addB(a[0], a[1], a[3]); return 0; });
    vm.bind("UnitBehaviorRemove", [this, change](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t {
        if (!UOK(0)) return 0;
        auto i = units[a[0]].beh.find(a[1]);
        if (i == units[a[0]].beh.end()) return 0;
        bool gone = a[2] < 0 || i->second <= a[2];
        if (gone) units[a[0]].beh.erase(i); else i->second -= a[2];
        change(a[0], a[1], a[2], gone ? 1 : 4);
        return 0;
    });
    N(UnitBehaviorCount) if (!UOK(0)) return 0; auto i = units[a[0]].beh.find(a[1]); return i == units[a[0]].beh.end() ? 0 : i->second; E
    N(UnitHasBehavior2) return UOK(0) && units[a[0]].beh.count(a[1]); E
    N(UnitGetAttributePoint) if (!UOK(0)) return 0; return units[a[0]].custom[1000000 + a[1] * 2 + a[2]]; E
    N(UnitSetAttributePoint) if (UOK(0)) units[a[0]].custom[1000000 + a[1] * 2 + a[2]] = a[3]; E
    N(UnitCargoCreate) if (!UOK(0)) return 0; std::vector<int> g; int box = a[0]; std::string ty = S(1);
        for (int i = 0; i < std::min(a[2], 64); i++) { int u = makeUnit(ty, units[box].owner, units[box].x, units[box].y, 0); units[u].in = box; units[box].cargo.push_back(u); g.push_back(u); } lastCargo = group(g); E
    N(UnitCargoLastCreatedGroup) return lastCargo; E
    N(UnitGroupSelect) if (GOK(0) && a[1] >= 0 && a[1] < 32) for (int u : groups[a[0]]) { if (a[2]) units[u].selected |= 1u << a[1]; else units[u].selected &= ~(1u << a[1]); } E
    N(UnitSelect) if (UOK(0) && a[1] >= 0 && a[1] < 32) { if (a[2]) units[a[0]].selected |= 1u << a[1]; else units[a[0]].selected &= ~(1u << a[1]); } E
    N(UnitIsSelected) return UOK(0) && a[1] >= 0 && a[1] < 32 && (units[a[0]].selected >> a[1] & 1); E

    // ---- unit groups
    N(UnitGroupEmpty) return group({}); E
    N(UnitGroupAdd) if (GOK(0) && UOK(1)) { auto &g = groups[a[0]]; if (std::find(g.begin(), g.end(), a[1]) == g.end()) g.push_back(a[1]); } E
    N(UnitGroupRemove) if (GOK(0)) { auto &g = groups[a[0]]; g.erase(std::remove(g.begin(), g.end(), a[1]), g.end()); } E
    N(UnitGroupAddUnitGroup) if (GOK(0) && GOK(1)) { auto o = groups[a[1]]; auto &g = groups[a[0]]; for (int u : o) if (std::find(g.begin(), g.end(), u) == g.end()) g.push_back(u); } E
    N(UnitGroupRemoveUnitGroup) if (GOK(0) && GOK(1)) { auto o = groups[a[1]]; auto &g = groups[a[0]]; for (int u : o) g.erase(std::remove(g.begin(), g.end(), u), g.end()); } E
    N(UnitGroupClear) if (GOK(0)) groups[a[0]].clear(); E
    N(UnitGroupHasUnit) return GOK(0) && std::find(groups[a[0]].begin(), groups[a[0]].end(), a[1]) != groups[a[0]].end(); E
    N(UnitGroupCount) if (!GOK(0)) return 0; int n = 0; for (int u : groups[a[0]]) n += !units[u].removed && (a[1] == 0 || (a[1] == 1) == units[u].alive); return n; E
    N(UnitGroupUnit) return GOK(0) && a[1] >= 1 && a[1] <= (int)groups[a[0]].size() ? groups[a[0]][a[1] - 1] : 0; E
    N(UnitGroupUnitFromEnd) if (!GOK(0)) return 0; int n = (int)groups[a[0]].size(), i = n - a[1]; return a[1] >= 1 && i >= 0 && i < n ? groups[a[0]][i] : 0; E
    N(UnitGroupRandomUnit) if (!GOK(0)) return 0; std::vector<int> l; for (int u : groups[a[0]]) if (a[1] == 0 || (a[1] == 1) == units[u].alive) l.push_back(u); seed = seed * 1664525 + 1013904223; return l.empty() ? 0 : l[(seed >> 8) % l.size()]; E
    N(UnitGroupClosestToPoint) if (!GOK(0) || !PTOK(1)) return 0; int best = 0; double bd = 1e9; for (int u : groups[a[0]]) { Pt q{units[u].x, units[u].y, 0, 0}; double d = dist(q, points[a[1]]); if (units[u].alive && d < bd) { bd = d; best = u; } } return best; E
    N(UnitGroupCenterOfGroup) if (!GOK(0) || groups[a[0]].empty()) return 0; int64_t x = 0, y = 0; for (int u : groups[a[0]]) { x += units[u].x; y += units[u].y; } int64_t n = (int64_t)groups[a[0]].size(); return point((int32_t)(x / n), (int32_t)(y / n)); E
    N(UnitGroupSelected) std::vector<int> g; for (int i = 1; i < (int)units.size(); i++) if (units[i].alive && a[0] >= 0 && a[0] < 32 && (units[i].selected >> a[0] & 1)) g.push_back(i); return group(g); E
    N(UnitGroup) std::vector<int> g; const std::string &ty = S(0); int cap = a[4] > 0 ? a[4] : 1 << 30;
        for (int i = 1; i < (int)units.size() && (int)g.size() < cap; i++) { auto &u = units[i]; if (u.removed || u.in || u.stand || (!ty.empty() && vm.cstr(u.type) != ty) || (a[1] >= 0 && a[1] < 16 && u.owner != a[1])) continue; if (a[2] > 0 && !inside(a[2], u.x, u.y)) continue; if (!filterOk(a[3], u)) continue; g.push_back(i); }
        return group(g); E
    N(UnitGroupFilter) if (!GOK(2)) return group({}); std::vector<int> g; const std::string &ty = S(0); int cap = a[4] > 0 ? a[4] : 1 << 30;
        for (int i : groups[a[2]]) { auto &u = units[i]; if ((int)g.size() >= cap) break; if ((!ty.empty() && vm.cstr(u.type) != ty) || (a[1] >= 0 && a[1] < 16 && u.owner != a[1]) || !filterOk(a[3], u)) continue; g.push_back(i); } return group(g); E
    N(UnitGroupFilterRegion) if (!GOK(0)) return group({}); std::vector<int> g; for (int i : groups[a[0]]) if (inside(a[1], units[i].x, units[i].y)) g.push_back(i); return group(g); E

    // ---- orders
    N(AbilityCommand) Ord o; o.abil = S(0); o.cmd = a[1]; return newOrder(o); E
    N(Order) if (a[0] <= 0) return 0; return newOrder(orders[a[0]]); E
    N(OrderTargetingPoint) if (a[0] <= 0) return 0; Ord o = orders[a[0]]; o.kind = 1; if (PTOK(1)) { o.x = points[a[1]].x; o.y = points[a[1]].y; } return newOrder(o); E
    N(OrderTargetingUnit) if (a[0] <= 0) return 0; Ord o = orders[a[0]]; o.kind = 2; o.unit = a[1]; return newOrder(o); E
    N(OrderGetTargetUnit) return a[0] > 0 && a[0] < (int)orders.size() ? orders[a[0]].unit : 0; E
    battle = std::make_shared<Battle>(*this);             // orders, weapons, effects, behaviours
}
