// Builds a Scene from the running map.
#include "scene.h"
#include <algorithm>
#include <cmath>
#include <cstring>

using gx::fl;

const SUnit *Scene::unit(int id) const {
    auto i = std::lower_bound(units.begin(), units.end(), id, [](const SUnit &a, int b) { return a.id < b; });
    return i != units.end() && i->id == id ? &*i : nullptr;
}
static std::vector<std::string> cut(const std::string &s, char c) {
    std::vector<std::string> o(1);
    for (char q : s) if (q == c) o.emplace_back(); else if (q != '\r') o.back() += q;
    return o;
}
void SceneMaker::load(const std::function<std::string(const char *)> &text) {
    auto name = [](const std::string &s) { return s == "-" ? std::string() : s; };
    auto look = [&](const std::string &s) { auto i = looks.find(s); return i == looks.end() ? -1 : i->second; };
    for (auto &l : cut(text("fx.tsv"), '\n')) { auto f = cut(l, '\t'); if (f.size() >= 7) fx[f[0]] = {name(f[1]), name(f[3]), look(f[2] + "@" + f[5]), look(f[4] + "@" + f[6])}; }
    for (auto &l : cut(text("deaths.tsv"), '\n')) { auto f = cut(l, '\t'); if (f.size() >= 6) { Death d; d.sound = name(f[1]); d.voice = name(f[2]); d.body = look(f[3]); d.say = name(f[5]); deaths[f[0]] = d; } }
    for (auto &l : cut(text("beams.tsv"), '\n')) { auto f = cut(l, '\t'); if (f.size() >= 4 && look(f[2]) >= 0) { if (f[0][0] == '@') trail[f[0].substr(1)] = look(f[2]); else beams[f[0]].push_back({f[1][0], look(f[2])}); } }
    for (auto &l : cut(text("tints.tsv"), '\n')) { auto f = cut(l, '\t'); if (f.size() >= 5) tints[f[0]].push_back({name(f[1]), {(float)atof(f[2].c_str()), (float)atof(f[3].c_str()), (float)atof(f[4].c_str())}}); }
    for (auto &l : cut(text("shields.tsv"), '\n')) {
        auto f = cut(l, '\t');
        int k = f.size() > 2 ? (f[0] == "V" ? f[1][0] : f[2][0]) : 0;
        k = k == 'F' ? 0 : k == 'H' ? 1 : k == 'A' ? 2 : -1;
        if (k < 0) continue;
        if (f[0] == "V" && f.size() >= 8) plates[k] = {look("a:" + f[2]), look("a:" + f[3]), (float)atof(f[4].c_str()), (float)atof(f[5].c_str()), (float)atof(f[6].c_str()), (float)atof(f[7].c_str())};
        else if (f[0] == "E") shieldHit[f[1]] = k;
    }
    for (auto &l : cut(text("units.tsv"), '\n')) { auto f = cut(l, '\t'); if (f.size() == 2 && f[1] == "-") quiet.insert(f[0]); }
    for (auto &l : cut(text("casts.tsv"), '\n')) { auto f = cut(l, '\t'); if (f.size() >= 4) castAnim[f[0] + ":" + f[1] + ":" + f[2]] = f[3]; }
    for (auto &l : cut(text("links.tsv"), '\n')) { auto f = cut(l, '\t'); if (f.size() >= 13) links[f[0] + ":" + f[1] + ":" + f[2]].push_back({f[3][0], name(f[4]), name(f[5]), look(f[6] + "@" + f[7]), (float)atof(f[8].c_str()), (float)atof(f[9].c_str()), atoi(f[10].c_str()), f[11][0] == '-' ? (char)0 : f[11][0], f[12][0] == '1', f[12][0] == '2'}); }
}
void SceneMaker::spark(Host &h, int look, double x, double y, float hgt, float face, int unit, int team, float scale, char spot) {
    if (look < 0 || sparks.size() > sparksMost || hypot(x - h.view.x.v, y - h.view.y.v) > reach) return;
    Spark s;
    s.t.id = ++ids; s.t.look = look; s.t.x = (float)x; s.t.y = (float)y; s.t.h = hgt; s.t.face = face; s.t.unit = unit; s.t.team = team; s.t.loop = false; s.t.scale = scale; s.t.spot = spot;
    s.t0 = h.now; s.len = look < (int)length.size() ? std::max(250.f, std::min(6000.f, length[look])) : 1000;
    sparks.push_back(s);
}
float SceneMaker::size(Host &h, const Link &k, int u) {
    float s = k.size;
    if (u <= 0 || u >= (int)h.units.size()) return s;
    auto i = looks.find(h.vm.cstr(h.units[u].type));
    const size_t at = i == looks.end() ? wide.size() : (size_t)i->second;
    if (k.fit > 0) s *= k.fit * (at < wide.size() ? wide[at] : .5f);
    else if (k.inherit & 2 && at < base.size()) s *= base[at];
    if (k.inherit & 1) s *= (float)h.battle->st(u).scale;
    return s;
}
void SceneMaker::speak(Host &h, int u) {
    if (u <= 0 || u >= (int)h.units.size() || h.units[u].owner != h.human || !h.units[u].alive) return;
    auto d = deaths.find(h.vm.cstr(h.units[u].type));
    if (d != deaths.end() && !d->second.say.empty()) h.hear(d->second.say);
}
void SceneMaker::listen(Host &h) {
    Host *p = &h;
    h.battle->onEffect = [this, p](const std::string &id, const Node &n, bool over) {
        Host &h = *p;
        auto near = [&](const P2 &a) { return hypot(a.x - h.view.x.v, a.y - h.view.y.v) < reach; };
        if (!near(n.s) && !near(n.t)) return;
        auto tall = [&](int u) { return u > 0 && u < (int)h.units.size() ? (float)(h.battle->st(u).def->height + fl(h.units[u].h)) : 0.f; };
        auto face = [&](int u) { return u > 0 && u < (int)h.units.size() ? (float)fl(h.units[u].face) : 270.f; };
        int src = n.source ? n.source : n.caster;
        P2 from = src > 0 && src < (int)h.units.size() ? P2{fl(h.units[src].x), fl(h.units[src].y)} : n.s;
        if (!over) {
            auto i = fx.find(id);
            if (i != fx.end()) {
                auto &f = i->second;
                if (!f.launchSound.empty()) h.hearAt(f.launchSound, from.x, from.y);
                if (!f.hitSound.empty()) h.hearAt(f.hitSound, n.t.x, n.t.y);
                if (f.launch >= 0) { float a = face(src) * .0174533f, r = src > 0 ? (float)h.battle->st(src).def->radius : 0; spark(h, f.launch, from.x + cosf(a) * r, from.y + sinf(a) * r, tall(src) + .5f, face(src), 0, n.player); }
                if (f.hit >= 0) spark(h, f.hit, n.t.x, n.t.y, tall(n.target) + (n.target ? .45f : .05f), (float)(atan2(from.y - n.t.y, from.x - n.t.x) * 57.29578), n.target, n.player);
            }
        }
        auto bm = over ? beams.end() : beams.find(id);
        if (bm != beams.end()) for (auto &k : bm->second) if (k.style != 'c' && (n.target > 0 || hypot(n.t.x - from.x, n.t.y - from.y) < 25)) {
            Spark *old = nullptr;                                               // one that sweeps on instead of a new one
            if (k.style == 's') for (auto &q : sparks) if (q.t.beam && q.t.unit == src && q.t.look == k.look && h.now - q.t0 < q.len) { old = &q; break; }
            if (!old) { size_t had = sparks.size(); spark(h, k.look, from.x, from.y, tall(src) + .6f, face(src), src, n.player); if (sparks.size() == had) continue; old = &sparks.back(); old->t.beam = true; }
            old->t.aim = n.target; old->t.tx = (float)n.t.x; old->t.ty = (float)n.t.y; old->t.th = tall(n.target) + (n.target ? .5f : .05f);
            if (k.style == 's') old->len = (float)(h.now - old->t0) + 330;
        }
        auto l = links.find("E:" + id + (over ? ":Stop" : ":Start"));
        if (l != links.end()) for (auto &k : l->second) {
            int u = k.at == 'C' ? n.caster : k.at == 'S' || k.at == 'O' ? src : n.target;
            P2 at = u > 0 && u < (int)h.units.size() ? P2{fl(h.units[u].x), fl(h.units[u].y)} : k.at == 'C' ? n.c : k.at == 'S' ? n.s : n.t;
            if (!k.only.empty() && (src <= 0 || h.vm.cstr(h.units[src].type) != k.only)) continue;
            if (k.hold && k.look >= 0) {
                Spark *old = nullptr;
                for (auto &q : sparks) if (q.hold && q.t.unit == u && q.t.look == k.look) { old = &q; break; }
                if (!old) { size_t had = sparks.size(); spark(h, k.look, at.x, at.y, tall(u), face(u), u, n.player, size(h, k, u), k.spot); if (sparks.size() == had) continue; old = &sparks.back(); old->hold = old->t.loop = true; }
                old->len = (float)(h.now - old->t0) + 700;
                continue;
            }
            if (!k.sound.empty()) h.hearAt(k.sound, at.x, at.y);
            spark(h, k.look, at.x, at.y, tall(u), face(u), k.at == 'E' ? 0 : u, n.player, size(h, k, u), k.at == 'E' ? 0 : k.spot);
        }
    };
    h.battle->onAbil = [this, p](const std::string &id, const char *stage, const Node &n) {
        Host &h = *p;
        if (!castAnim.empty() && n.caster > 0 && n.caster < (int)h.units.size()) {         // the caster lifts its arms, aims, works
            auto c = castAnim.find(id + ":" + stage + ":" + h.vm.cstr(h.units[n.caster].type));
            if (c != castAnim.end()) spellOf[n.caster] = {c->second, h.now, !strcmp(stage, "Channel")};
        }
        auto l = links.find("A:" + id + ":" + stage);
        if (l == links.end() || hypot(n.c.x - h.view.x.v, n.c.y - h.view.y.v) > reach) return;
        for (auto &k : l->second) {
            const int u = k.at == 'T' ? n.target : n.caster;
            const bool is = u > 0 && u < (int)h.units.size();
            const P2 at = is ? P2{fl(h.units[u].x), fl(h.units[u].y)} : k.at == 'T' ? n.t : n.c;
            if (!k.only.empty() && (n.caster <= 0 || h.vm.cstr(h.units[n.caster].type) != k.only)) continue;
            if (!k.sound.empty()) h.hearAt(k.sound, at.x, at.y);
            spark(h, k.look, at.x, at.y, is ? (float)(h.battle->st(u).def->height + fl(h.units[u].h)) : 0.f, is ? (float)fl(h.units[u].face) : 270.f, u, n.player, size(h, k, u), k.spot);
        }
    };
    h.battle->onHit = [this, p](int u, int by, const std::string &eff, double done, double, double left) {      // shields that take a blow light up
        Host &h = *p;
        if (done <= 0 || u <= 0 || u >= (int)h.units.size() || (left <= 0 && (u >= (int)shieldWas.size() || shieldWas[u] <= 0))) return;
        if (u < (int)shieldWas.size()) shieldWas[u] = (float)left;
        auto i = shieldHit.find(eff);
        if (i == shieldHit.end()) return;
        const Plate &k = plates[i->second];
        auto &q = h.units[u];
        double x = fl(q.x), y = fl(q.y);
        if (k.look < 0 || hypot(x - h.view.x.v, y - h.view.y.v) > reach) return;
        double a = fl(q.face) * .0174533;
        if (by > 0 && by < (int)h.units.size() && by != u && (h.units[by].x != q.x || h.units[by].y != q.y)) a = atan2(fl(h.units[by].y) - y, fl(h.units[by].x) - x);
        auto w = looks.find(h.vm.cstr(q.type));
        float r = w != looks.end() && w->second < (int)wide.size() ? wide[w->second] : (float)h.battle->st(u).def->radius;
        if (k.hi > 0) r = std::max(k.lo, std::min(k.hi, r));
        const float tall = (float)(h.battle->st(u).def->height + fl(q.h));
        spark(h, k.look, x, y, tall, (float)(a * 57.29578), u, q.owner, r, 'c');
        const float big = k.strong > k.weak ? std::max(0.f, std::min(1.f, (float)(done - k.weak) / (k.strong - k.weak))) : .5f;      // light blows make small ripples
        if (k.ripple >= 0) spark(h, k.ripple, x + cos(a) * r, y + sin(a) * r, tall + std::min(r, 1.f) * .8f, (float)(a * 57.29578), 0, q.owner, .6f + .6f * big, 0);
    };
    h.battle->onBehavior = [this, p](int u, int32_t b, bool on) {
        Host &h = *p;
        auto l = links.find("B:" + h.vm.cstr(b) + (on ? ":On" : ":Off"));
        if (l == links.end() || u <= 0 || u >= (int)h.units.size()) return;
        double x = fl(h.units[u].x), y = fl(h.units[u].y);
        for (auto &k : l->second) if (k.only.empty() || k.only == h.vm.cstr(h.units[u].type)) { if (!k.sound.empty()) h.hearAt(k.sound, x, y); if ((on && k.once) || (!on && h.units[u].alive)) spark(h, k.look, x, y, (float)(h.battle->st(u).def->height + fl(h.units[u].h)), 270, u, h.units[u].owner, size(h, k, u), k.spot); }
    };
}
std::shared_ptr<Scene> SceneMaker::make(Host &h) {
    auto sp = std::make_shared<Scene>();
    Scene &s = *sp;
    Battle &b = *h.battle;
    s.t = h.now; s.human = h.human; s.frames = h.frames;
    s.cx = (float)h.view.x.v; s.cy = (float)h.view.y.v;
    s.fov = (float)h.view.par[0].v; s.dist = (float)h.view.par[4].v; s.pitch = (float)h.view.par[5].v; s.yaw = (float)h.view.par[6].v; s.lift = (float)h.view.par[8].v;
    if (!h.light.empty()) s.light = h.light;
    s.fade = (float)h.fade; s.world = h.worldShown; s.locked = h.view.locked; s.bounded = h.view.bounded;
    for (int i = 0; i < 4; i++) s.bound[i] = (float)h.view.b[i];
    auto named = [&](const std::string &s) { auto i = looks.find("m:" + s); size_t n = s.find('#'); return i == looks.end() && n != std::string::npos ? looks.find("m:" + s.substr(0, n)) : i; };      // a model, or one of its variations
    auto look = [&](int32_t type) {
        auto i = cache.find(type);
        if (i != cache.end()) return i->second;
        auto k = looks.find(h.vm.cstr(type));
        return cache[type] = k == looks.end() ? -1 : k->second;
    };
    double T = b.t();
    for (int i = std::max(1, b.firstLive); i < (int)h.units.size(); i++) {
        auto &q = h.units[i];
        bool dead = !q.alive;
        if (q.in || q.removed || (dead && (!q.goneAt || h.now - q.goneAt > 6000)) || q.stateOn.count(10)) continue;
        US &z = b.st(i);
        SUnit u;
        u.id = i; u.look = look(q.type); u.owner = q.owner; u.team = q.color >= 0 ? q.color : q.owner;
        u.x = (float)fl(q.x); u.y = (float)fl(q.y); u.face = (float)fl(q.face); u.scale = (float)z.scale;
        u.h = (float)(z.def->height + fl(q.h)); u.radius = (float)z.def->radius; u.air = z.def->air;
        u.selected = q.selected >> h.human & 1; u.noDraw = z.m.has("NoDraw");
        if (dead) {
            u.anim = 'd'; u.age = (float)(h.now - q.goneAt);
            auto d = deaths.find(h.vm.cstr(q.type));
            if (d != deaths.end()) {
                if (d->second.body >= 0) u.look = d->second.body;
                if (h.now - q.goneAt < 62) { if (!d->second.sound.empty()) h.hearAt(d->second.sound, u.x, u.y); if (!d->second.voice.empty()) h.hearAt(d->second.voice, u.x, u.y); }
            }
        }
        else if (T - z.swungAt < .7) { u.anim = 'a'; u.age = (float)((T - z.swungAt) * 1000); }
        else { u.anim = T - z.moving < .15 ? 'w' : 's'; u.age = (float)(h.now % 100000000 + i * 377 % 4000); }
        if (!spellOf.empty()) {
            auto c = spellOf.find(i);
            if (c != spellOf.end()) {
                const Spell &k = c->second;
                const int64_t age = h.now - k.at;
                if (dead || u.anim == 'w' || (k.hold ? z.channels <= 0 || age > 20000 : age > 1300)) spellOf.erase(c);
                else { u.act = k.act; u.age = (float)age; if (!k.hold) u.anim = 'a'; }      // once through, or held while it channels
            }
        }
        u.flash = !dead && T - z.fired < .09;
        u.life = (float)fl(q.prop[0]); u.lifeMax = (float)fl(q.prop[2]); u.energy = (float)fl(q.prop[4]); u.energyMax = (float)fl(q.prop[6]); u.shield = (float)fl(q.prop[8]); u.shieldMax = (float)fl(q.prop[10]);
        auto own = h.mainActor.find(i);
        if (own != h.mainActor.end()) {                        // what the script did to its look
            auto &a = h.actors[own->second];
            u.scale *= (float)at(a.size, h.now); u.alpha = (float)at(a.opacity, h.now); u.h += (float)a.h; u.noDraw |= a.hidden; u.rgb = a.rgb;
            memcpy(u.tint, a.tint, sizeof u.tint);
            if (!a.anim.empty() && u.anim == 's') { u.act = a.anim; u.age = (float)(h.now - a.animAt); }
            if (!a.model.empty()) { auto k = named(a.model); if (k != looks.end()) u.look = k->second; }
        }
        if (!dead && !tints.empty()) {                         // the colour its behaviours give it; of several, one
            const float *c = nullptr;
            for (auto &e : q.beh) {
                auto t = tintOf.find(e.first);
                if (t == tintOf.end()) { auto l = tints.find(h.vm.cstr(e.first)); t = tintOf.emplace(e.first, l == tints.end() ? nullptr : &l->second).first; }
                if (t->second) for (auto &k : *t->second) if (k.only.empty() || k.only == h.vm.cstr(q.type)) c = k.rgb;
            }
            if (c) for (int j = 0; j < 3; j++) u.tint[j] *= c[j];
        }
        if ((int)shieldWas.size() <= i) shieldWas.resize(h.units.size() + 64);
        shieldWas[i] = u.shield;
        s.units.push_back(u);
        if (!dead && hypot(u.x - s.cx, u.y - s.cy) < reach - 5) for (auto &e : q.beh) {
            auto c = auras.find(e.first);
            if (c == auras.end()) { auto l = links.find("B:" + h.vm.cstr(e.first) + ":On"); c = auras.emplace(e.first, l == links.end() ? nullptr : &l->second).first; }
            if (c->second) for (auto &k : *c->second) if (k.look >= 0 && !k.once && (k.only.empty() || k.only == h.vm.cstr(q.type))) {
                SThing t;
                t.scale = size(h, k, i); t.spot = k.spot;
                t.id = (int64_t)i << 32 | (uint32_t)(e.first << 4) | (uint32_t)(&k - c->second->data() & 15); t.look = k.look; t.unit = i; t.x = u.x; t.y = u.y; t.h = u.h; t.face = u.face; t.team = u.team; t.age = (float)(h.now % 100000000);
                s.things.push_back(t);
            }
        }
    }
    for (size_t i = 1; i < h.actors.size(); i++) {             // models the script put up
        auto &a = h.actors[i];
        if (!a.alive || a.main || a.hidden || a.mute) continue;
        auto k = a.model.empty() ? looks.find("a:" + a.name) : named(a.model);
        if (k == looks.end()) { if (!looks.empty() && a.name != "SiteHosted") b.missing["model not in the pack: " + (a.model.empty() ? a.name : a.model)]++; a.mute = true; continue; }
        SThing t;
        t.id = 1ll << 41 | (int64_t)i; t.look = k->second; t.x = (float)a.x; t.y = (float)a.y; t.h = (float)a.h; t.face = (float)a.face; t.scale = (float)at(a.size, h.now); t.alpha = (float)at(a.opacity, h.now);
        t.rgb = a.rgb; t.age = (float)(h.now - a.animAt); t.act = a.anim; t.loop = a.loop;
        memcpy(t.tint, a.tint, sizeof t.tint);
        if (a.unit > 0 && a.unit < (int)h.units.size()) {
            auto &q = h.units[a.unit];
            if (!q.alive || q.in || q.removed) { if (!q.alive && h.now - a.born > 1000) a.alive = false; continue; }
            t.unit = a.unit; t.x = (float)fl(q.x); t.y = (float)fl(q.y); t.h += (float)(b.st(a.unit).def->height + fl(q.h)); t.team = q.color >= 0 ? q.color : q.owner;
            if (a.face == 270) t.face = (float)fl(q.face);
            t.spot = a.spot.find("verhead") != std::string::npos ? 'o' : a.spot.find("enter") != std::string::npos ? 'c' : 0;
        }
        if (hypot(t.x - s.cx, t.y - s.cy) < 60) s.things.push_back(t);
    }
    auto follow = [&](SThing &t) {
        if (t.unit > 0 && t.unit < (int)h.units.size() && h.units[t.unit].alive) { auto &q = h.units[t.unit]; t.x = (float)fl(q.x); t.y = (float)fl(q.y); t.h = (float)(b.st(t.unit).def->height + fl(q.h)) + .6f; }
        if (t.aim > 0 && t.aim < (int)h.units.size() && h.units[t.aim].alive) { auto &q = h.units[t.aim]; t.tx = (float)fl(q.x); t.ty = (float)fl(q.y); t.th = (float)(b.st(t.aim).def->height + fl(q.h)) + .5f; }
    };
    for (auto &q : held) q.second.loop = false;                                  // beams that last: new, going on, gone
    for (auto &p : b.persists) {
        if (p.done || p.cancelled || !p.n) continue;
        auto bm = beams.find(p.eff);
        if (bm == beams.end()) continue;
        const Node &n = *p.n;
        int src = n.source ? n.source : n.caster;
        if (src <= 0 || src >= (int)h.units.size() || !h.units[src].alive) continue;
        for (auto &k : bm->second) if (k.style == 'c') {
            int64_t key = (int64_t)(uintptr_t)p.n.get() ^ (int64_t)k.look << 48;
            auto e = held.find(key);
            if (e == held.end()) { SThing t; t.id = ++ids; t.look = k.look; t.beam = true; t.unit = src; t.team = n.player; t.age = (float)-(h.now % 100000000); e = held.emplace(key, t).first; }
            SThing &t = e->second;
            t.loop = true; t.aim = n.target; t.tx = (float)n.t.x; t.ty = (float)n.t.y; t.th = .05f;
            follow(t);
        }
    }
    for (auto i = held.begin(); i != held.end(); ) {
        SThing t = i->second;
        if (t.loop) { t.age += (float)(h.now % 100000000); if (hypot(t.x - s.cx, t.y - s.cy) < reach) s.things.push_back(t); ++i; continue; }
        t.act = "death"; t.age = 0;
        if (sparks.size() < sparksMost) sparks.push_back({t, h.now, 260});
        i = held.erase(i);
    }
    for (auto &k : sparks) {
        SThing t = k.t;
        if (t.beam) { follow(t); t.age = (float)(h.now - k.t0); s.things.push_back(t); continue; }
        t.age = (float)(h.now - k.t0);
        if (t.unit > 0 && t.unit < (int)h.units.size() && h.units[t.unit].alive) { t.x = (float)fl(h.units[t.unit].x); t.y = (float)fl(h.units[t.unit].y); }
        s.things.push_back(t);
    }
    sparks.erase(std::remove_if(sparks.begin(), sparks.end(), [&](const Spark &k) { return h.now - k.t0 > k.len || h.now < k.t0; }), sparks.end());
    for (auto &m : b.missiles) {
        if (m.ride || (!quiet.empty() && quiet.count(m.ammo))) continue;     // a unit that flies itself is drawn as itself; of the others the game shows nothing either
        auto k = looks.find(m.ammo);
        if (k == looks.end() && !h.cat.find("unit", m.ammo)) { quiet.insert(m.ammo); continue; }
        if (!m.id) const_cast<Missile &>(m).id = ++missileIds;
        s.missiles.push_back({m.id, k == looks.end() ? -1 : k->second, m.n->player, (float)m.p.x, (float)m.p.y, (float)m.h, atan2f((float)m.dir.y, (float)m.dir.x) * 57.29578f});
        auto tr = trail.empty() ? trail.end() : trail.find(m.ammo);
        if (tr == trail.end() || hypot(m.p.x - s.cx, m.p.y - s.cy) > reach) continue;
        SThing t;                                              // a beam from the missile to what it flies at
        t.id = (1ll << 53) + m.id; t.look = tr->second; t.beam = t.loop = true; t.team = m.n->player; t.age = (float)(m.age * 1000);
        t.x = (float)m.p.x; t.y = (float)m.p.y; t.h = (float)m.h; t.tx = (float)m.to.x; t.ty = (float)m.to.y; t.th = .05f;
        if (m.target > 0 && m.target < (int)h.units.size() && h.units[m.target].alive) { auto &q = h.units[m.target]; t.aim = m.target; t.tx = (float)fl(q.x); t.ty = (float)fl(q.y); t.th = (float)(b.st(m.target).def->height + fl(q.h)) + .5f; }
        s.things.push_back(t);
    }
    // the interface, back to front
    std::vector<std::pair<int, int>> dl, cl;
    for (int i = 1; i < (int)h.dialogs.size(); i++) { auto &d = h.dialogs[i]; if (d.alive && (d.vis >> h.human & 1)) dl.push_back({d.prio, i}); }
    std::sort(dl.begin(), dl.end());
    auto text = [&](int c, int p) -> const std::string & { return h.text(h.prop(c, p, h.human)); };
    for (auto &dd : dl) {
        auto &d = h.dialogs[dd.second];
        if (d.unit && (d.unit >= (int)h.units.size() || !h.units[d.unit].alive || h.units[d.unit].in)) continue;
        float da = 1 - (float)fl(d.alpha) / 100, r[4];
        if (d.image && !d.full) {
            h.dialogRect(dd.second, shapeW, shapeH, r);
            SUi u; u.type = 100; u.owner = dd.second; u.unit = d.unit; u.x = r[0]; u.y = r[1]; u.w = r[2]; u.h = r[3]; u.alpha = da;
            s.ui.push_back(u);
        }
        cl.clear();
        for (int c : d.ctl) if (h.controls[c].alive && h.controls[c].dialog == dd.second && h.visible(c, h.human)) cl.push_back({h.prop(c, 35, h.human), c});
        std::sort(cl.begin(), cl.end());
        for (auto &cc : cl) {
            int c = cc.second;
            auto &o = h.controls[c];
            h.rect(c, h.human, shapeW, shapeH, r);
            SUi u;
            u.control = c; u.type = o.type; u.owner = dd.second; u.unit = d.unit; u.x = r[0]; u.y = r[1]; u.w = r[2]; u.h = r[3];
            double gone = o.seeThrough;
            if (h.now < o.st1) gone = o.stFrom + (o.seeThrough - o.stFrom) * (h.now - o.st0) / std::max<int64_t>(1, o.st1 - o.st0);
            u.alpha = da * (1 - (float)gone / 100);
            if (u.alpha <= .004f && o.type != 3) continue;
            u.image = text(c, 4); u.imageType = h.prop(c, 5, h.human); u.hover = text(c, 31); u.text = text(c, 1); u.style = text(c, 3); u.tip = text(c, 11);
            u.color = (uint32_t)h.prop(c, 6, h.human); u.blend = h.prop(c, 30, h.human); u.enabled = h.prop(c, 13, h.human) != 0;
            u.grey = h.prop(c, 37, h.human) != 0; u.tiled = h.prop(c, 32, h.human) != 0; u.rot = (float)fl(h.prop(c, 33, h.human));
            double lo = fl(h.prop(c, 8, h.human)), hi = fl(h.prop(c, 9, h.human));
            u.value = hi > lo ? (float)((fl(h.prop(c, 10, h.human)) - lo) / (hi - lo)) : 0;
            if (o.type == 5 || o.type == 6) { for (int32_t t : o.items) u.items.push_back(h.text(t)); u.chosen = h.prop(c, 23, h.human); }
            if (o.type == 9) u.text = text(c, 21);
            s.ui.push_back(std::move(u));
        }
    }
    for (size_t i = 1; i < h.tags.size(); i++) {
        auto &g = h.tags[i];
        if (!g.alive || !g.text) continue;
        STag t{h.text(g.text), (float)fl(g.x), (float)fl(g.y), (float)fl(g.h), g.unit, 0xFFFFFFFF};
        if (g.unit > 0 && g.unit < (int)h.units.size()) { if (!h.units[g.unit].alive) continue; t.x = (float)fl(h.units[g.unit].x); t.y = (float)fl(h.units[g.unit].y); }
        s.tags.push_back(t);
    }
    for (auto &m : h.msgs) if (h.now - m.at < 15000) s.msgs.push_back(m);
    auto list = [&](const char *name, int *to) { auto v = h.vm.globalAt.find(name); if (v != h.vm.globalAt.end()) for (int p = 1; p < 9; p++) to[p] = h.vm.mem[v->second + p]; };      // the script's own lists
    list("gv_playerHP", s.life); list("gv_e78EA9E5AEB6E69C80E7BB88E5908DE6ACA1", s.place);
    s.ended = h.ended;
    if (enlarge) widen(s);
    spread(s);
    return sp;
}
// The map's buttons are made for a monitor and a mouse. On a small screen what sits in a corner grows out of that corner, the card and the windows grow where they are.
// The map writes the two army values into one box, one from the left and one from the right: from ten thousand on they meet.
// Each gets a half of its own, and the faces beside them move outwards by as much.
void SceneMaker::spread(Scene &s) const {
    SUi *a = nullptr, *b = nullptr;
    for (auto &u : s.ui) { if (u.style == "_unit_res_A") a = &u; else if (u.style == "_unit_res_B") b = &u; }
    if (!a || !b || a->owner != b->owner || fabsf(a->x - b->x) > 1 || fabsf(a->w - b->w) > 1 || a->text.empty() || b->text.empty()) return;
    const float z = a->zoom, more = 25 * z, left = a->x - more, right = a->x + a->w + more, half = (right - left) / 2 - 5 * z, l = a->x, r = a->x + a->w;
    for (auto &u : s.ui) if (u.type == 2 && u.y < 60 && u.image.find("ui_avatar") != std::string::npos) {
        if (u.x + u.w <= l + 4 && u.x + u.w > l - 60) u.x -= more; else if (u.x >= r - 4 && u.x < r + 60) u.x += more;
    }
    a->x = left; a->w = half; b->x = right - half; b->w = half;
}
void SceneMaker::widen(Scene &s) const {
    const float W = 1200.f * shapeW / shapeH, H = 1200;
    struct Box { int owner, unit; float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f; int buttons = 0, zone = 0; };
    std::vector<Box> d;                                        // the parts of a dialog follow one another
    for (auto &u : s.ui) {
        if (d.empty() || d.back().owner != u.owner) { d.push_back({}); d.back().owner = u.owner; d.back().unit = u.unit; }
        if (!u.unit && (u.x + u.w <= 0 || u.y + u.h <= 0 || u.x >= W || u.y >= H)) continue;
        Box &x = d.back();
        x.l = std::min(x.l, u.x); x.t = std::min(x.t, u.y); x.r = std::max(x.r, u.x + u.w); x.b = std::max(x.b, u.y + u.h);
        x.buttons += u.type >= 3 && u.type <= 6;
    }
    Box m;                                                     // the windows in the middle, together
    for (auto &x : d) {
        if (x.unit || x.l > x.r) continue;
        float cx = (x.l + x.r) / 2 / W, cy = (x.t + x.b) / 2 / H;
        bool large = x.r - x.l > H * .98f || x.b - x.t > H * .45f;
        x.zone = large ? 5 : (cy < .25f ? 0 : cy > .6f ? 6 : 3) + (cx < .33f ? 1 : cx > .67f ? 3 : 2);
        if (x.zone == 5 && x.buttons) { m.l = std::min(m.l, x.l); m.t = std::min(m.t, x.t); m.r = std::max(m.r, x.r); m.b = std::max(m.b, x.b); }
    }
    const float mk = m.l < m.r ? std::max(1.f, std::min(1.35f, std::min(W * .97f / (m.r - m.l), H * .97f / (m.b - m.t)))) : 1;
    const float mx = (m.l + m.r) / 2, my = (m.t + m.b) / 2, mw = (m.r - m.l) / 2 * mk, mh = (m.b - m.t) / 2 * mk;
    const float tx = std::min(std::max(mx, mw + 8), W - mw - 8), ty = std::min(std::max(my, mh + 8), H - mh - 8);
    size_t at = 0;
    for (auto &u : s.ui) {
        while (at < d.size() && d[at].owner != u.owner) at++;
        if (at == d.size()) break;
        const Box &x = d[at];
        float k = 1, ax = 0, ay = 0, bx, by;                   // grows by k; the point a comes to lie at b
        switch (x.zone) {
            case 1: k = 1.3f; break;
            case 2: k = 1.2f; ax = W / 2; break;
            case 3: k = 1.25f; ax = W; break;
            case 7: k = 1.3f; ay = H; break;
            case 9: k = 1.25f; ax = W; ay = H; break;
            case 0: if (x.unit && x.buttons > 1 && x.r - x.l >= 300) k = 1.45f; break;
        }
        bx = ax; by = ay;
        if (x.zone && mk > 1 && x.zone != 1 && x.zone != 2 && x.zone != 3) {
            float cx = (x.l + x.r) / 2, cy = (x.t + x.b) / 2;
            if (cx > m.l && cx < m.r && cy > m.t && cy < m.b) { k = mk; ax = mx; ay = my; bx = tx; by = ty; }
        }
        if (k == 1 && ax == bx) continue;
        u.x = bx + (u.x - ax) * k; u.y = by + (u.y - ay) * k; u.w *= k; u.h *= k; u.zoom = k;
    }
}
