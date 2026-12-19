// Battle rules: units and what they do - orders, movement, weapons, abilities, automatic casting. The effects are in battle_fx.cpp.
// Every number comes from the game data the Host has loaded; nothing about a particular unit is written here.
#include "battle.h"
#include <algorithm>
#include <cmath>
#include <cstring>

using gx::fl;
using gx::fx;
static const double EPS = .004;                                    // steps are whole milliseconds, game time is not

// ---------------------------------------------------------------- abilities
const ADef &Battle::adef(const std::string &id) {
    auto i = adefs.find(id);
    if (i != adefs.end()) return i->second;
    ADef d;
    d.id = id;
    d.sid = h.vm.str(id);
    auto e = h.cat.find("abil", id);
    if (e) {
        d.known = true;
        d.cls = e->cls;
        auto on = [&](const char *f) { return flag("abil", id, f); };
        d.kind = d.cls == "CAbilEffectTarget" ? ADef::TARGET : d.cls == "CAbilEffectInstant" ? ADef::INSTANT : d.cls == "CAbilAugment" ? ADef::AUGMENT : d.cls == "CAbilMorph" ? ADef::MORPH : ADef::OTHER;
        d.automatic = on("Flags[AutoCast]") && on("Flags[AutoCastOn]");
        d.defensive = str("abil", id, "AutoCastAcquireLevel", "Offensive") == "Defensive";
        d.moves = on("Flags[AllowMovement]"); d.transient = on("Flags[Transient]");
        auto &ef = names("abil", id, "Effect");
        d.effect = ef.empty() ? id : ef[0];
        if (d.kind == ADef::AUGMENT) d.effect = str("abil", id, "Effect", id.c_str());        // a single one, not a list
        d.prepEffect = str("abil", id, "PrepEffect");
        d.range = num("abil", id, "Range", 5);
        d.slop = num("abil", id, "RangeSlop", 1);
        d.arc = std::max(num("abil", id, "Arc") / 2, num("abil", id, "ArcSlop", 11.25));
        d.scan = num("abil", id, "AutoCastRange", d.range);
        d.prep = num("abil", id, "PrepTime") + num("abil", id, "CastIntroTime");
        d.finish = num("abil", id, "FinishTime") + num("abil", id, "CastOutroTime");
        d.firm[0] = on("UninterruptibleArray[Prep]"); d.firm[1] = on("UninterruptibleArray[Cast]"); d.firm[2] = on("UninterruptibleArray[Channel]"); d.firm[3] = on("UninterruptibleArray[Finish]");
        d.energy = num("abil", id, "Cost[0].Vital[Energy]");
    d.life = num("abil", id, "Cost[0].Vital[Life]");          // stimpacks cost life
    d.shields = num("abil", id, "Cost[0].Vital[Shields]");
        d.cool = num("abil", id, "Cost[0].Cooldown.TimeUse");
        d.key = str("abil", id, "Cost[0].Cooldown.Link", ("Abil/" + id).c_str());
        d.chargeKey = str("abil", id, "Cost[0].Charge.Link", ("Abil/" + id).c_str());
        d.chargeMax = (int)num("abil", id, "Cost[0].Charge.CountMax");
        d.chargeStart = (int)num("abil", id, "Cost[0].Charge.CountStart");
        d.chargeUse = (int)num("abil", id, "Cost[0].Charge.CountUse");
        d.chargeTime = num("abil", id, "Cost[0].Charge.TimeUse");
        d.needs = str("abil", id, "CmdButtonArray[Execute].Requirements");
        d.marker = str("abil", id, "Marker", ("Abil/" + id).c_str());
        d.countMin = (int)num("abil", id, "AutoCastCountMin");
    d.countMax = (int)num("abil", id, "AutoCastCountMax");
        d.f = filter(str("abil", id, "AutoCastFilters"));
        d.tf = filter(str("abil", id, "TargetFilters"));
        for (auto x : h.cat.list("abil", id, "TargetSorts")) for (auto &k : x->kids) if (k.name == "SortArray") d.sorts.push_back(val(&k));
        if (d.kind == ADef::MORPH) for (auto x : h.cat.list("abil", id, "InfoArray")) {
            if (auto v = x->get("Unit")) { if (!v->empty()) d.to = *v; }
            d.morphMore = attrNum(x, "RandomDelayMax", d.morphMore);
            double longest = -1;
            for (auto &s : x->kids) if (s.name == "SectionArray") {
                auto ix = s.get("index");
                double delay = 0, dur = 0;
                for (auto &k : s.kids) {
                    auto q = k.get("index");
                    if (k.name == "DurationArray") (q && *q == "Delay" ? delay : dur) = atof(val(&k).c_str());
                    if (k.name == "EffectArray" && q && *q == "Start" && !val(&k).empty()) d.start.push_back(val(&k));
                }
                if (ix && (*ix == "Stats" || *ix == "Abils" || *ix == "Actor")) longest = std::max(longest, delay + dur);
                if (ix && *ix == "Stats") d.morphSwitch = delay;
            }
            if (longest >= 0) d.morph = longest;
        }
    }
    auto &o = adefs[id] = d;
    o.valid = conds("abil", id, "AutoCastValidatorArray");
    return o;
}
const std::vector<const ADef *> &Battle::autos(const UDef &d) {
    auto i = autoOf.find(&d);
    if (i != autoOf.end()) return i->second;
    std::vector<const ADef *> o;
    for (auto &a : d.abils) { const ADef &x = adef(a); if (x.automatic && x.kind != ADef::OTHER) o.push_back(&x); }
    return autoOf[&d] = o;
}
std::string Battle::whyNot(int u, const ADef &a) {
    US &s = st(u);
    if (s.abilOff.count(a.id)) return "off by script";
    if (s.m.abilOff.count(a.id)) return "off by behaviour";
    if (s.m.classOff.count(a.cls) && !s.m.abilOn.count(a.id)) return "class off";
    if (s.m.has("DisableAbils") && !s.m.abilOn.count(a.id)) return "abilities disabled";
    auto i = s.cd.find(a.key);
    if (i != s.cd.end() && i->second > t() + EPS) return "cooling down";
    if (a.energy > 0 && fl(h.units[u].prop[4]) + 1e-3 < a.energy) return "no energy";
    if (a.life > 0 && fl(h.units[u].prop[0]) <= a.life + 1e-3) return "too little life";
    if (a.shields > 0 && fl(h.units[u].prop[8]) + 1e-3 < a.shields) return "too little shields";
    if (a.chargeUse > 0 && a.chargeMax > 0 && s.charges[a.chargeKey].first < a.chargeUse) return "no charges";
    if (!metAt(u, a.needs)) return "requirement not met";
    return "may";
}
bool Battle::mayUse(int u, const ADef &a) {
    US &s = st(u);
    if (s.dirty) recompute(u);
    if (s.abilOff.count(a.id) || s.m.abilOff.count(a.id)) return false;
    if ((s.m.classOff.count(a.cls) || s.m.has("DisableAbils")) && !s.m.abilOn.count(a.id)) return false;
    auto i = s.cd.find(a.key);
    if (i != s.cd.end() && i->second > t() + EPS) return false;
    if (a.energy > 0 && fl(h.units[u].prop[4]) + 1e-3 < a.energy) return false;
    if (a.life > 0 && fl(h.units[u].prop[0]) <= a.life + 1e-3) return false;           // must live through paying it
    if (a.shields > 0 && fl(h.units[u].prop[8]) + 1e-3 < a.shields) return false;
    if (a.chargeUse > 0 && a.chargeMax > 0) {
        auto &c = s.charges[a.chargeKey];
        if (!c.second && !c.first) c = {a.chargeStart > 0 ? a.chargeStart : 0, t() + a.chargeTime};
        while (c.first < a.chargeMax && a.chargeTime > 0 && c.second <= t() + EPS) { c.first++; c.second += a.chargeTime; }
        if (c.first < a.chargeUse) return false;
    }
    return metAt(u, a.needs);
}
void Battle::pay(int u, const ADef &a) {
    US &s = st(u);
    if (a.energy > 0) h.units[u].prop[4] = std::max(0, h.units[u].prop[4] - fx(a.energy));
    if (a.life > 0) h.units[u].prop[0] = std::max(1, h.units[u].prop[0] - fx(a.life));
    if (a.shields > 0) { h.units[u].prop[8] = std::max(0, h.units[u].prop[8] - fx(a.shields)); s.hurt = t(); }
    if (a.cool > 0) s.cd[a.key] = t() + a.cool;
    if (a.chargeUse > 0 && a.chargeMax > 0) { auto &c = s.charges[a.chargeKey]; if (c.first >= a.chargeMax) c.second = t() + a.chargeTime; c.first -= a.chargeUse; if (!c.first && !c.second) c.second = t() + a.chargeTime; }
    else if (a.cool <= 0 && a.chargeTime > 0) s.cd[a.key] = t() + a.chargeTime;
}

bool Battle::order(int u, const Ord &o, int queue) {
    if (!there(u) || (u < (int)us.size() && us[u].keeper)) return false;
    const ADef &d = adef(o.abil);
    if (!d.known) return false;
    const std::string &c = d.cls;
    US &s = st(u);
    if (s.dirty) recompute(u);
    if (!ask.compare(0, 7, "orders:") && s.def->id == ask.substr(7)) printf("O\t%.2f\t%d\t%s %d kind %d unit %d (%s) at %.1f,%.1f queue %d | now %s castAt %.2f energy %.0f\n", t(), u, o.abil.c_str(), o.cmd, o.kind, o.unit, o.unit > 0 && o.unit < (int)h.units.size() ? h.text(h.units[o.unit].type).c_str() : "", fl(o.x), fl(o.y), queue, s.q.empty() ? "-" : s.q[0].o.abil.c_str(), s.castAt, fl(h.units[u].prop[4]));      // ask=orders:TYPE: every order this type gets
    if (!s.def->can(o.abil)) {                                     // the script also says attack2 and means the attack the unit has
        bool same = false;
        if (c == "CAbilAttack" || c == "CAbilMove" || c == "CAbilStop") for (auto &z : s.def->abils) if (adef(z).cls == c) { same = true; break; }
        if (!same) { missing["order refused, not on the unit: " + o.abil + " " + s.def->id]++; return false; }
    }
    if (!ask.empty() && o.abil == ask) missing["asked for " + o.abil + " " + s.def->id + (s.abilOff.count(o.abil) ? " off by script" : s.m.abilOff.count(o.abil) ? " off by behaviour" : s.m.classOff.count(c) ? " class off" : s.m.has("DisableAbils") ? " abilities disabled" : "")]++;
    if (s.abilOff.count(o.abil) || s.m.abilOff.count(o.abil) || (s.m.classOff.count(c) && !s.m.abilOn.count(o.abil)) || (s.m.has("DisableAbils") && c != "CAbilMove" && c != "CAbilAttack" && c != "CAbilStop")) { if (c != "CAbilMove" && c != "CAbilAttack" && c != "CAbilStop") audit("order refused: " + whyNot(u, d), o.abil, u); return false; }
    Ctx x;
    x.unit = u; x.player = h.units[u].owner;
    x.order = h.newOrder(o);
    h.fire(E_ORDER, x, [&](const Reg &r) { return (!r.unit || r.unit == u) && (r.a <= 0 || (h.orders[r.a].abil == o.abil && h.orders[r.a].cmd == o.cmd)); });
    if (!there(u)) return false;
    Act a;
    a.o = o;
    a.kind = c == "CAbilMove" ? (o.cmd == 2 ? A_HOLD : o.cmd == 3 || o.cmd == 1 ? A_ATTACK : A_MOVE) : c == "CAbilAttack" ? A_ATTACK : c == "CAbilStop" ? A_STOP : A_CAST;
    US &z = st(u);
    if (a.kind == A_CAST) {
        audit(mayUse(u, d) ? "ordered" : "ordered but " + whyNot(u, d), o.abil, u);
        if (!ask.empty() && o.abil == ask) missing["told to " + o.abil + " " + z.def->id + (z.morphTo.empty() ? "" : ", already at it") + (mayUse(u, d) ? "" : ", may not") + " -> " + d.to + " in " + std::to_string(d.morph) + (d.start.empty() ? "" : " " + d.start[0])]++;
        if (!z.morphTo.empty() && (c == "CAbilMorph" || c == "CAbilEffectInstant" || c == "CAbilBehavior")) return false;      // busy with that already
        if (c == "CAbilEffectInstant" || c == "CAbilBehavior" || c == "CAbilMorph") return cast(u, a.o);           // no approach needed
        if (c == "CAbilMerge") {                                    // two units that were both told to merge become one
            US &m = st(u);
            m.q.clear(); m.target = 0; m.swing = 0;
            m.merge = o.abil;
            int mate = 0;
            double near = 12;
            for (int v : live) if (v != u && there(v) && h.units[v].owner == h.units[u].owner && us[v].merge == o.abil) { double d = len(fl(h.units[v].x - h.units[u].x), fl(h.units[v].y - h.units[u].y)); if (d < near) { near = d; mate = v; } }
            audit(mate ? "merge started" : "merge waiting for a mate", o.abil, u);
            if (mate) { us[u].merge = us[mate].merge = "-"; merges.push_back({u, mate, h.cat.field("abil", o.abil, "Info.Unit"), num("abil", o.abil, "Info.Time"), t()}); }
            return true;
        }
        if (c != "CAbilEffectTarget") { missing["ability " + c]++; return false; }
        if (!mayUse(u, d)) return false;
    }
    if (queue == 0 || a.kind == A_STOP) {                          // what it is in the middle of may have to be finished first
        bool keeps = !z.q.empty() && z.q[0].kind == A_CAST && z.castAt > 0 && (z.q[0].self || adef(z.q[0].o.abil).firm[0] || adef(z.q[0].o.abil).firm[1]);
        Act first = keeps ? z.q[0] : Act();
        if (ask == "audit" && !keeps && !z.q.empty() && z.q[0].kind == A_CAST) { const Act &f = z.q[0]; bool same = f.o.abil == o.abil && f.o.cmd == o.cmd && f.o.kind == o.kind && f.o.unit == o.unit; audit(std::string(same ? "replaced by the same order" : "replaced by another order") + (z.castAt > 0 ? " while preparing" : " while walking"), f.o.abil, u); }
        z.q.clear();
        if (keeps) z.q.push_back(first); else z.castAt = 0;
        if (z.channels > 0 && !adef(h.vm.cstr(z.channelOf)).firm[2]) cut(u, 2);
        if (a.kind == A_STOP) { z.target = 0; z.swing = 0; z.heal.target = 0; return true; }
        if (a.kind == A_MOVE) { z.swing = 0; z.target = 0; z.heal.target = 0; if (z.beams && !wdef(z.swingWith).moving) { if (ask == "cut") missing["cut " + z.def->id + " by an order to move"]++; cut(u, 1); } }
        else if (o.kind == 2) z.target = 0;
    }
    if (queue == 2) z.q.insert(z.q.begin(), a); else z.q.push_back(a);
    z.stuck = 0;
    return true;
}
bool Battle::groupOrder(std::vector<int> g, Ord o, int queue) {        // a small group sent to a far place keeps its formation, a wide one closes up
    const std::string &c = adef(o.abil).cls;
    double lx = 1e9, ly = 1e9, hx = -1e9, hy = -1e9;
    int air = 0, n = 0;
    if (o.kind == 1 && (c == "CAbilMove" || c == "CAbilAttack")) for (int u : g) {
        if (!there(u) || !st(u).def || st(u).def->speed <= 0) continue;
        double x = fl(h.units[u].x), y = fl(h.units[u].y);
        lx = std::min(lx, x); ly = std::min(ly, y); hx = std::max(hx, x); hy = std::max(hy, y);
        air += st(u).def->air; n++;
    }
    double wide = air == 0 ? tune("ground", 8) : air == n ? tune("air", 8) : tune("mixed", 6), tx = fl(o.x), ty = fl(o.y);       // CGame: AirFormationDiameter, MixedFormationDiameter
    bool keep = n > 1 && len(hx - lx, hy - ly) <= wide && (tx < lx || tx > hx || ty < ly || ty > hy);
    double mx = (lx + hx) / 2, my = (ly + hy) / 2;
    bool any = false;
    for (int u : g) {
        Ord q = o;
        if (keep && there(u)) { q.x += h.units[u].x - fx(mx); q.y += h.units[u].y - fx(my); }
        any |= order(u, q, queue);
    }
    return any;
}
bool Battle::cast(int u, const Ord &o) {
    const ADef &a = adef(o.abil);
    if (!mayUse(u, a)) return false;
    Node n;
    n.caster = n.source = u; n.player = h.units[u].owner; n.abil = a.sid;
    place(n.c, u); place(n.s, u);
    n.target = o.kind == 2 ? o.unit : o.kind == 0 ? u : 0;
    n.t = {fl(o.x), fl(o.y)};
    if (n.target) place(n.t, n.target);
    if (onAbil) onAbil(o.abil, "Cast", n);
    if (a.cls == "CAbilBehavior") {
        auto &l = names("abil", o.abil, "BehaviorArray");
        if (l.empty()) return false;
        int32_t b = h.vm.str(l[0]);
        pay(u, a);
        if (o.cmd == 1) dropBehavior(u, b, -1, false); else addBehavior(u, b, 1, nullptr, 0);
    }
    else if (a.kind == ADef::MORPH) {
        if (a.to.empty() || !h.cat.find("unit", a.to)) return false;
        pay(u, a);
        startMorph(u, a);
    }
    else {
        auto &l = names("abil", o.abil, "Effect");
        std::string eff = l.empty() ? a.id : l[std::min<size_t>(std::max(0, o.cmd), l.size() - 1)];
        pay(u, a);
        run(eff, n);
        if (onAbil && there(u) && st(u).channels > 0) onAbil(o.abil, "Channel", n);
    }
    if (u >= (int)h.units.size()) return true;
    casts++;
    audit(autoing ? "cast by itself" : "cast", o.abil, u);
    Ctx c;
    c.unit = u; c.player = h.units[u].owner; c.unit2 = n.target;
    c.order = h.newOrder(o);
    int stage = h.C("c_unitAbilStageExecute");
    h.fire(E_ABILITY, c, [&](const Reg &r) { return (!r.unit || r.unit == u) && (r.b == stage || r.b < 0) && (r.a <= 0 || (h.orders[r.a].abil == o.abil && h.orders[r.a].cmd == o.cmd)); });
    return true;
}
void Battle::startMorph(int u, const ADef &a) {
    double late = a.morphMore > 0 ? rnd() * a.morphMore : 0, wait = a.morph + late;
    for (auto &e : a.start) if (there(u)) { Node n = here(nullptr, u); run(e, n); }
    if (!there(u)) return;
    if (wait < .05) { morph(u, a.to); return; }
    US &s = st(u);
    s.morphTo = a.to; s.morphAt = t() + wait; s.swing = 0;
    s.morphSwitchAt = t() + std::min(wait, a.morphSwitch >= 0 ? a.morphSwitch + late : wait); s.morphed = false;      // a hellion is a hellbat .33 s in, though busy for 4 s: replays never see hellions die mid-change
}
void Battle::morph(int u, const std::string &to) {
    Unit &x = h.units[u];
    double life = x.prop[2] ? (double)x.prop[0] / x.prop[2] : 1, sh = x.prop[10] ? (double)x.prop[8] / x.prop[10] : 1;
    auto old = st(u).def->innate;
    x.type = h.vm.str(to);
    US &s = st(u);
    auto now = s.def->innate;
    for (double &m : s.maxAdd) m = 0;
    s.target = 0; s.look = 0; s.swing = 0;
    x.prop[2] = fx(num("unit", to, "LifeMax", 0, x.owner)); x.prop[0] = (int32_t)(x.prop[2] * life);
    x.prop[10] = fx(num("unit", to, "ShieldsMax", 0, x.owner)); x.prop[8] = (int32_t)(x.prop[10] * sh);
    x.prop[20] = x.prop[41] = fx(s.def->speed);
    x.prop[23] = fx(s.def->radius);
    x.prop[35] = fx(num("unit", to, "LifeArmor"));
    recompute(u);
    for (auto &b : old) if (std::find(now.begin(), now.end(), b) == now.end()) dropBehavior(u, h.vm.str(b), -1, false);
    for (auto &b : now) if (there(u) && std::find(old.begin(), old.end(), b) == old.end()) addBehavior(u, h.vm.str(b), 1, nullptr, 0);
}

// Abilities that are set to be used by themselves: the unit looks for somebody to use them on.
bool Battle::autocast(int u) {
    if (t() < us[u].autoAt) return false;
    us[u].autoAt = t() + .185 + (u & 1) * .062;
    const UDef &d = *us[u].def;
    auto &l = autos(d);
    if (l.empty()) return false;
    int own = h.units[u].owner;
    Node n;
    n.caster = n.source = u; n.player = own;
    place(n.c, u); n.s = n.c;
    for (const ADef *a : l) {
        if (a->kind == ADef::AUGMENT || !there(u)) continue;
        if (!mayUse(u, *a)) { if (ask == "audit") audit("auto skipped: " + whyNot(u, *a), a->id, u); continue; }
        Ord o;
        o.abil = a->id; o.cmd = 0;
        struct Back { const ADef *&p, *v; ~Back() { p = v; } } back{askAbil, askAbil};
        askAbil = a;
        if (a->kind == ADef::TARGET) {
            auto near = around(n.c.x, n.c.y, a->scan + d.radius);
            Node z = n;
            near.erase(std::remove_if(near.begin(), near.end(), [&](const std::pair<double, int> &q) {
                int v = q.second;
                if ((v == u && (a->tf.exc & bSelf)) || !passes(a->f, v, u, own) || !passes(a->tf, v, u, own)) return true;
                if (!a->defensive && (st(v).def->untargetable || st(v).m.has("Untargetable") || !enemies(own, h.units[v].owner))) return true;
                if (a->defensive && enemies(own, h.units[v].owner)) return true;
                z.target = v; place(z.t, v);
                return !all(a->valid, z) || !valid(a->effect, z);
            }), near.end());
            if (near.empty()) continue;
            if (!a->sorts.empty()) sorted(a->sorts, near, n);
            else if (!a->defensive) std::stable_sort(near.begin(), near.end(), [&](const std::pair<double, int> &p, const std::pair<double, int> &q) { return st(p.second).def->priority > st(q.second).def->priority; });
            int v = near[0].second;
            o.kind = 2; o.unit = v;
            if (d.speed <= 0 && gap(u, v) > a->range + .05) continue;
            mark(v, h.vm.str(a->marker), u, t() + .3);
            if (gap(u, v) <= a->range + .05 && (a->transient || a->moves) && a->prep <= 0) { askAbil = nullptr; autoing = true; bool did = cast(u, o); autoing = false; if (did && !a->transient) return true; continue; }
            Act c;
            c.kind = A_CAST; c.o = o; c.self = true;
            US &s = st(u);
            s.q.insert(s.q.begin(), c);
            s.castAt = 0; s.stuck = 0;
            return true;
        }
        n.target = u; n.t = n.c;                                   // used on the spot
        if (a->countMin > 0 || a->kind == ADef::MORPH) {           // with somebody near, or without
            int k = 0;
            for (auto &q : around(n.c.x, n.c.y, a->scan + d.radius)) k += q.second != u && passes(a->f, q.second, u, own);
            if (a->countMin > 0 ? k < a->countMin : k > a->countMax) continue;
        }
        if (!all(a->valid, n) || (a->kind == ADef::INSTANT && !valid(a->effect, n))) continue;
        o.kind = 0;
        askAbil = nullptr;
        autoing = true; bool did = cast(u, o); autoing = false;
        if (did && !a->transient) return true;
        if (!there(u)) return true;
    }
    return false;
}
void Battle::augment(int u, int v) {                               // what is added to an attack on the way there, such as a charge
    for (const ADef *a : autos(*us[u].def)) {
        if (a->kind != ADef::AUGMENT) continue;
        if (!mayUse(u, *a)) { if (ask == "audit") audit("augment skipped: " + whyNot(u, *a), a->id, u); continue; }
        Node n;
        n.caster = n.source = u; n.player = h.units[u].owner; n.target = v; n.abil = a->sid;
        place(n.c, u); n.s = n.c; place(n.t, v);
        if (!all(a->valid, n) || !valid(a->effect, n)) { if (ask == "audit") audit("augment not valid", a->id, u); continue; }
        pay(u, *a);
        casts++;
        audit("cast by itself", a->id, u);
        if (onAbil) onAbil(a->id, "Cast", n);
        run(a->effect, n);
        return;
    }
}
bool Battle::healing(int u, double dt) {
    US &s = us[u];
    if (!s.heal.target) return false;
    int v = s.heal.target;
    Heal g = s.heal;
    Unit &x = h.units[u];
    bool ok = there(v) && h.units[v].prop[g.vital] < h.units[v].prop[g.vital + 2] && (g.cost <= 0 || x.prop[4] > 0) && gap(u, v) <= g.range + 1;
    if (!ok) { s.heal.target = 0; return false; }
    Unit &y = h.units[v];
    double add = std::min(g.rate * s.m.get("HealDealtMultiplier", 1) * s.m.get("TimeScale", 1) * dt, fl(y.prop[g.vital + 2] - y.prop[g.vital]) + .001);
    if (g.cost > 0) { add = std::min(add, fl(x.prop[4]) / g.cost); x.prop[4] = std::max(0, x.prop[4] - fx(add * g.cost)); }
    y.prop[g.vital] = std::min(y.prop[g.vital + 2], y.prop[g.vital] + std::max(1, fx(add)));
    mark(v, h.vm.str(str("effect", g.eff, "Marker", ("Effect/" + g.eff).c_str())), u, t() + .15);
    turn(u, fl(y.x - x.x), fl(y.y - x.y), dt);
    return true;
}

// ---------------------------------------------------------------- ammunition and training
const std::vector<const GDef *> &Battle::makers(const UDef &d) {
    auto i = makersOf.find(&d);
    if (i != makersOf.end()) return i->second;
    std::vector<const GDef *> o;
    int slots = 1;
    for (auto &a : d.abils) { auto e = h.cat.find("abil", a); if (e && e->cls == "CAbilQueue") slots = std::max(slots, (int)num("abil", a, "QueueCount", 1)); }
    for (auto &a : d.abils) {
        auto e = h.cat.find("abil", a);
        if (!e || (e->cls != "CAbilArmMagazine" && e->cls != "CAbilTrain")) continue;
        auto known = gdefs.find(a);
        if (known != gdefs.end()) { o.push_back(&known->second); continue; }
        GDef g;
        g.id = a; g.sid = h.vm.str(a);
        std::string row = "InfoArray[Ammo1]";
        if (e->cls == "CAbilTrain") {                              // only what is set to be trained again and again
            g.trains = true;
            row.clear();
            std::set<std::string> seen;
            for (auto x : h.cat.list("abil", a, "InfoArray")) if (auto ix = x->get("index")) if (seen.insert(*ix).second && flag("abil", a, "InfoArray[" + *ix + "].Flags[AutoCast]") && flag("abil", a, "InfoArray[" + *ix + "].Flags[AutoCastOn]")) { row = "InfoArray[" + *ix + "]"; break; }
            if (row.empty()) continue;
            std::map<int, std::string> at;
            std::string want = row.substr(10, row.size() - 11);
            for (auto x : h.cat.list("abil", a, "InfoArray")) if (auto ix = x->get("index")) if (*ix == want) {
                if (auto v = x->get("Unit")) at[0] = *v;
                int next = at.empty() ? 0 : at.rbegin()->first + 1;
                for (auto &k : x->kids) if (k.name == "Unit") { auto n = k.get("index"); int to = n ? atoi(n->c_str()) : next++; if (k.get("removed")) at.erase(to); else at[to] = val(&k); }
            }
            for (auto &q : at) if (!q.second.empty()) g.units.push_back(q.second);
            g.atOnce = slots;
            g.effect = str("abil", a, row + ".Effect");
        }
        else {
            g.unit = str("abil", a, row + ".Unit");
            g.start = (int)num("abil", a, row + ".CountStart");
            g.external = flag("abil", a, row + ".Flags[External]");
            g.builds = flag("abil", a, row + ".Flags[AutoBuild]") && flag("abil", a, row + ".Flags[AutoBuildOn]");
            g.most = (int)num("abil", a, "MaxCount");
            g.leash = num("abil", a, "Leash", 1000);
            g.make = str("abil", a, "EffectArray[Create]");
            g.release = str("abil", a, "EffectArray[Release]");
            for (auto x : h.cat.list("abil", a, "ExternalAngle")) g.angles.push_back(atof(val(x).c_str()));
            if (g.unit.empty() || !h.cat.find("unit", g.unit)) continue;
        }
        g.time = num("abil", a, row + ".Time");
        g.needs = str("abil", a, row + ".Button.Requirements");
        gdefs[a] = g;
        o.push_back(&gdefs[a]);
    }
    return makersOf[&d] = o;
}
int Battle::room(int player, const GDef &d) {
    int most = d.most > 0 ? d.most : 1 << 20;
    if (d.needs.empty()) return most;
    const std::string &node = str("requirement", d.needs, "NodeArray[Use]");
    auto e = h.cat.find("requirementnode", node);
    auto &ops = list("requirementnode", node, "OperandArray");
    if (e && ops.size() > 1 && (e->cls == "CRequirementLT" || e->cls == "CRequirementLTE") && str("requirementnode", val(ops[0]), "Count.State").find("AtUnit") != std::string::npos)      // fewer than so many at this unit
        return std::min(most, (int)require(val(ops[1]), player) + (e->cls == "CRequirementLTE"));
    return met(player, d.needs) ? most : 0;
}
void Battle::load(int u, size_t k) {                               // one more piece of ammunition
    const GDef &d = *us[u].makes[k].d;
    int v = h.makeUnit(d.unit, h.units[u].owner, h.units[u].x, h.units[u].y, h.units[u].face);
    US &s = st(v);
    s.keeper = u; s.external = d.external; s.leash = d.leash;
    auto &l = us[u].makes[k].units;
    if (!d.angles.empty()) {                                       // takes the first place that is free
        for (double a : d.angles) { bool free = true; for (int q : l) free &= us[q].angle != a; if (free) { s.angle = a; break; } }
    }
    l.push_back(v);
    kept.push_back(v);
    if (d.external) live.push_back(v); else h.units[v].in = u;
    Ctx q; q.player = h.units[u].owner; q.unit = u; q.unit2 = v;
    int32_t by = d.sid;
    h.fire(E_CREATED, q, [&](const Reg &r) { return (!r.unit || r.unit == u) && (h.vm.cstr(r.s).empty() || r.s == by); });
    if (!d.make.empty()) { Node n; n.caster = n.source = u; n.player = h.units[u].owner; n.target = v; place(n.c, u); n.s = n.t = n.c; run(d.make, n); }
}
void Battle::supply(int u) {
    if (!us[u].fitted) {
        us[u].fitted = true;
        us[u].makes.clear();
        for (auto g : makers(*us[u].def)) { Make m; m.d = g; us[u].makes.push_back(m); }
        for (size_t k = 0; k < us[u].makes.size(); k++) for (int i = 0; i < us[u].makes[k].d->start; i++) load(u, k);
    }
    for (size_t k = 0; k < us[u].makes.size(); k++) {
        Make &m = us[u].makes[k];
        const GDef &d = *m.d;
        if (d.trains) {
            if (!m.due) { m.due = t() + d.time; continue; }
            if (t() + EPS < m.due) continue;
            m.due += std::max(1.0, d.time);
            if (!metAt(u, d.needs)) continue;
            for (int i = 0; i < d.atOnce; i++) for (auto &ty : d.units) {
                if (!there(u) || !h.cat.find("unit", ty)) continue;
                double a = rnd() * 6.283, r = us[u].def->radius + .5;
                int v = h.makeUnit(ty, h.units[u].owner, h.units[u].x + fx(cos(a) * r), h.units[u].y + fx(sin(a) * r), h.units[u].face);
                place(v);
                live.push_back(v);
                h.lastUnit = v;
                Ctx q; q.player = h.units[u].owner; q.unit = u; q.unit2 = v;
                int32_t by = d.sid;
                h.fire(E_CREATED, q, [&](const Reg &r) { return (!r.unit || r.unit == u) && (h.vm.cstr(r.s).empty() || r.s == by); });
                if (!d.effect.empty() && there(v)) { Node n; n.caster = n.source = u; n.player = h.units[u].owner; n.target = v; place(n.c, u); n.s = n.c; place(n.t, v); run(d.effect, n); }
            }
            continue;
        }
        m.units.erase(std::remove_if(m.units.begin(), m.units.end(), [&](int v) { return v >= (int)h.units.size() || !h.units[v].alive || us[v].keeper != u; }), m.units.end());
        if (t() >= m.capAt) { m.cap = room(h.units[u].owner, d); m.capAt = t() + 1; }
        int n = (int)m.units.size();
        if (!d.builds || n >= m.cap) { m.due = 0; continue; }
        if (!m.due) { m.due = t() + d.time; continue; }
        if (t() + EPS < m.due) continue;
        m.due = n + 1 < m.cap ? m.due + std::max(.0625, d.time) : 0;
        load(u, k);
        if (!there(u)) return;
    }
}
bool Battle::escorting(int u, double dt) {
    US &s = us[u];
    int k = s.keeper;
    Unit &x = h.units[u], &o = h.units[k];
    if (!there(k)) return true;
    if (s.external) {                                              // carried along beside it
        double a = (fl(o.face) + s.angle) / 57.29578, r = st(k).def->radius + s.def->radius + .25;
        x.x = o.x + fx(cos(a) * r); x.y = o.y + fx(sin(a) * r);
        if (!there(s.target)) x.face = o.face;
        return false;
    }
    int v = 0;
    for (int q : {us[k].target, us[k].swingAt}) if (!v && there(q) && canHit(u, q) >= 0 && gap(k, q) <= s.leash) v = q;
    if (!v && there(s.target) && canHit(u, s.target) >= 0 && gap(k, s.target) <= s.leash) v = s.target;
    if (v) { s.target = v; s.look = t() + 1; return false; }
    s.target = 0; s.swing = 0;
    if (moveTo(u, fl(o.x), fl(o.y), .5, dt)) x.in = k;             // back in the hangar
    return true;
}
void Battle::sweep() {                                             // ammunition goes down with whoever carried it
    for (size_t i = 0; i < kept.size(); i++) {
        int v = kept[i], k = v < (int)us.size() ? us[v].keeper : 0;
        if (k && h.units[v].alive) {
            if (k < (int)h.units.size() && h.units[k].alive && !h.units[k].removed) {
                if (h.units[v].owner != h.units[k].owner) { h.units[v].owner = h.units[k].owner; us[v].target = 0; }
                continue;
            }
            bool inside = h.units[v].in != 0;
            us[v].keeper = 0;
            h.killUnit(v, 0, inside || us[v].external);
        }
        kept[i] = kept.back(); kept.pop_back(); i--;
    }
}

// ---------------------------------------------------------------- weapons and movement
std::vector<std::string> Battle::weapons(int u) {
    std::vector<std::string> o;
    for (auto &a : arms(u)) o.push_back(a.d->id);
    return o;
}
double Battle::gap(int u, int v) { return std::max(0.0, len(fl(h.units[v].x - h.units[u].x), fl(h.units[v].y - h.units[u].y)) - st(u).def->radius - st(v).def->radius); }
int Battle::canHit(int u, int v) {
    if (!there(u) || !there(v) || !enemies(h.units[u].owner, h.units[v].owner)) return -1;
    US &q = st(v);
    if (q.def->untargetable || q.def->invulnerable || h.units[v].stateOn.count(8) || h.units[v].stateOn.count(10) || h.units[v].stateOff.count(18)) return -1;
    if (!q.m.flags.empty() && (q.m.has("Untargetable") || q.m.has("Invulnerable") || q.m.has("Stasis"))) return -1;
    auto &l = arms(u);
    for (size_t i = 0; i < l.size(); i++) if (passes(l[i].d->f, v, u, h.units[u].owner)) return (int)i;
    return -1;
}
int Battle::pick(int u, int v, double dist) {
    auto &l = arms(u);
    int far = -1;
    for (size_t i = 0; i < l.size(); i++) {
        if (!passes(l[i].d->f, v, u, h.units[u].owner)) continue;
        if (dist <= l[i].reach + .05 && dist + .05 >= l[i].d->minRange) return (int)i;
        if (far < 0 || l[i].reach > l[far].reach) far = (int)i;
    }
    return far;
}
int Battle::priority(int u, int v) {                               // whoever can hit back comes before whoever cannot
    int p = st(v).def->priority;
    if (tune("threat", 1) && p >= 20 && (st(v).m.has("Passive") || canHit(v, u) < 0)) p = (int)tune("harmless", 19);
    return p;
}
int Battle::acquire(int u, int above) {
    auto &l = arms(u);
    int own = h.units[u].owner;
    if (l.empty() || own <= 0 || own >= NPL) return 0;
    double scan = 0;
    for (auto &w : l) scan = std::max(scan, std::max(w.d->scan, w.reach + .5));
    scan += st(u).m.get("WeaponScanBonus");
    uint32_t foes = ~(ally[own] | 1u << own | 1u);
    double x = fl(h.units[u].x), y = fl(h.units[u].y), r = scan + st(u).def->radius, score = 1e18;
    int best = 0, x0 = std::max(0, (int)((x - r - 3) / CELL)), x1 = std::min(GW - 1, (int)((x + r + 3) / CELL)), y0 = std::max(0, (int)((y - r - 3) / CELL)), y1 = std::min(GH - 1, (int)((y + r + 3) / CELL));
    for (int j = y0; j <= y1; j++) for (int i = x0; i <= x1; i++) {
        if (!(owners[j * GW + i] & foes)) continue;                // nobody here to fight
        for (int v : grid[j * GW + i]) {
            if (!there(v) || !(foes >> (h.units[v].owner & 31) & 1)) continue;
            US &q = st(v);
            double away = std::max(0.0, len(fl(h.units[v].x) - x, fl(h.units[v].y) - y) - q.def->radius);
            if (away > r || (!q.m.flags.empty() && q.m.has("Benign"))) continue;
            int wi = canHit(u, v);
            if (wi < 0) continue;
            auto &w = arms(u)[wi];
            if ((w.d->acq.req || w.d->acq.exc) && !passes(w.d->acq, v, u, own)) continue;
            int p = priority(u, v);
            if (p <= above) continue;
            double s = away - 100.0 * p;
            if (w.d->sort && away <= w.reach && tune("angle", 1) > 0) {      // of those within reach the one in front, or the one closest to the last victim
                double ex = fl(h.units[v].x) - x, ey = fl(h.units[v].y) - y;
                if (w.d->sort == 1) { double a = fabs(fmod(atan2(ey, ex) * 57.29578 - fl(h.units[u].face) + 900, 360) - 180); s = a / 10 - 50 - 100.0 * p; }
                else if (t() - st(u).fired < 4) s = std::min(40.0, len(fl(h.units[v].x) - st(u).aim.x, fl(h.units[v].y) - st(u).aim.y)) - 50 - 100.0 * p;
            }
            if (s < score || (s == score && v < best)) { score = s; best = v; }
        }
    }
    return best;
}
double Battle::speedOf(int u) {
    US &s = us[u];
    double v = (fl(h.units[u].prop[20]) + s.pace) * s.m.get("MoveSpeedMultiplier", 1) * (1 + s.m.get("AdditiveMoveSpeedFactor") + s.m.get("UnifiedMoveSpeedFactor")) * s.m.get("TimeScale", 1);
    double top = s.m.get("MoveSpeedMaximum", 0), low = s.m.get("MoveSpeedMinimum", 0);
    if (top > 0) v = std::min(v, top);
    return std::max(v, low);
}
double Battle::rateOf(int u) { US &s = st(u); if (s.dirty) recompute(u); return us[u].rate; }
bool Battle::moveTo(int u, double x, double y, double stop, double dt) {
    US &s = us[u];
    Unit &q = h.units[u];
    double dx = x - fl(q.x), dy = y - fl(q.y), d = len(dx, dy);
    if (d <= stop) return true;
    if (s.m.has("SuppressMoving") || q.stateOn.count(24)) return false;     // a switched-off move ability only refuses move orders: casting and attacking still walk up (the game's own roots add SuppressMoving)
    double v = speedOf(u);
    if (v <= 0) return false;
    if (s.def->accel < 100) {                                      // flyers and other heavy things gather speed
        if (t() - s.moving > .15) s.rush = 0;
        s.rush = std::min(v, s.rush + (s.def->accel + s.m.get("AccelerationBonus")) * s.m.get("AccelerationMultiplier", 1) * dt);
        v = s.rush;
    }
    double k = std::min(v * dt, d - stop + 1e-3);
    double ux = dx / d, uy = dy / d;
    if (s.side) { double a = s.side * .9, c = cos(a), z = sin(a), w = ux * c - uy * z; uy = ux * z + uy * c; ux = w; }
    q.x += fx(ux * k); q.y += fx(uy * k);
    turn(u, ux, uy, dt);
    s.moving = t();
    return false;
}
double Battle::turn(int u, double dx, double dy, double dt) {
    if (!dx && !dy) return 0;
    double a = atan2(dy, dx) * 57.29578, was = fl(h.units[u].face), off = fmod(a - was + 900, 360) - 180;
    double can = (t() - us[u].moving < .1 ? us[u].def->turn : us[u].def->turnStill) * dt;
    double by = std::max(-can, std::min(can, off)), to = fmod(was + by + 720, 360);
    h.units[u].face = fx(to);
    return fabs(off - by);
}

void Battle::stepUnit(int u, double dt) {
    US &s = st(u);
    if (s.dirty) recompute(u);
    Unit &x = h.units[u];
    const UDef &d = *s.def;
    double ts = s.m.get("TimeScale", 1);
    // regeneration
    auto regen = [&](int at, double rate) { if (rate && x.prop[at] < x.prop[at + 2]) x.prop[at] = std::min(x.prop[at + 2], std::max(1, x.prop[at] + fx(rate * dt * ts))); };
    if (x.prop[0] < x.prop[2] && !s.m.has("SuppressLifeRegen")) regen(0, s.regen[0]);
    if (x.prop[4] < x.prop[6] && !s.m.has("SuppressEnergyRegen")) regen(4, s.regen[1]);
    if (x.prop[8] < x.prop[10] && t() - s.hurt > d.shieldDelay) regen(8, s.regen[2]);
    if (s.builtAt > 0) {                                          // forming
        if (t() + EPS < s.builtAt) {
            double k = .9 * dt / std::max(.1, s.builtAt - s.buildFrom);
            x.prop[0] = std::min(x.prop[2], x.prop[0] + fx(k * fl(x.prop[2]))); x.prop[8] = std::min(x.prop[10], x.prop[8] + fx(k * fl(x.prop[10])));
            return;
        }
        s.builtAt = 0;
    }
    if (s.merge == "-") return;                                   // busy merging
    if (!s.morphTo.empty()) {                                     // busy changing shape
        if (!s.morphed && t() + EPS >= s.morphSwitchAt) {
            std::string to = s.morphTo;
            morph(u, to);
            US &z = st(u);
            z.morphed = true;
            if (t() + EPS >= z.morphAt) { z.morphTo.clear(); z.morphed = false; }
            return;
        }
        if (t() + EPS < s.morphAt) return;
        std::string to = s.morphTo;
        bool done = s.morphed;
        s.morphTo.clear(); s.morphed = false;
        if (!done) morph(u, to);
        return;
    }
    if (s.m.has("Stun") || s.m.has("Stasis") || x.stateOn.count(9) || x.stateOn.count(10) || ts <= 0) {
        s.swing = 0; s.castAt = 0; s.heal.target = 0;
        if (s.beams) cut(u, 1);
        if (s.channels) cut(u, 2);
        return;
    }
    if (t() + EPS < s.busy) return;
    if (s.keeper && escorting(u, dt)) return;

    // a shot that has been started lands after its damage point
    bool marching = !s.q.empty() && s.q[0].kind == A_MOVE;
    if (s.swing > 0) {
        bool ok = there(s.swingAt) && canHit(u, s.swingAt) >= 0;
        if (ok && gap(u, s.swingAt) > s.swingReach + wdef(s.swingWith).slop) ok = false;
        if (!ok) { s.swing = 0; for (double &c : s.cool) c = std::min(c, t()); s.look = 0; }
        else {
            bool along = marching && wdef(s.swingWith).moving;     // fires without stopping
            if (!along) turn(u, fl(h.units[s.swingAt].x - x.x), fl(h.units[s.swingAt].y - x.y), dt);
            if (t() + EPS < s.swing) { if (along) moveTo(u, fl(s.q[0].o.x), fl(s.q[0].o.y), .1, dt); return; }
            s.swing = 0;
            place(s.aim, s.swingAt);
            const WDef &w = wdef(s.swingWith);
            Node n;
            n.caster = n.source = u; n.player = x.owner; n.target = s.swingAt; n.weapon = true; n.cast = ++shotNo; n.once = wdef(s.swingWith).once;
            place(n.c, u); place(n.s, u); place(n.t, n.target);
            shots++;
            s.fired = t();
            s.back = t() + w.back / s.rate;
            run(w.effect, n);
            return;
        }
    }
    Act *a = s.q.empty() ? nullptr : &s.q[0];
    auto next = [&] { if (!us[u].q.empty()) us[u].q.erase(us[u].q.begin()); us[u].target = 0; us[u].stuck = 0; us[u].side = 0; us[u].castAt = 0; };
    if (s.channels > 0 && !(a && a->kind != A_CAST && adef(h.vm.cstr(s.channelOf)).moves)) return;         // keeps an ability going
    if (s.beams > 0) {                                             // keeps its weapon on the target
        int v = s.swingAt;
        if ((marching && !wdef(s.swingWith).moving) || !there(v) || canHit(u, v) < 0 || gap(u, v) > s.swingReach + wdef(s.swingWith).slop) {
            if (ask == "cut") missing["cut " + d.id + (a && a->kind == A_MOVE ? " told to move" : !there(v) ? " victim gone" : canHit(u, v) < 0 ? " cannot hit" : " too far")]++;
            cut(u, 1);
        }
        else if (!marching) { turn(u, fl(h.units[v].x - x.x), fl(h.units[v].y - x.y), dt); return; }
    }
    bool holds = (a && a->kind == A_HOLD) || s.external;
    bool fights = !s.m.has("SuppressAttack") && !s.m.has("DisableWeapons") && !s.m.has("Passive") && !x.stateOn.count(5) && (s.m.classOff.empty() || !s.m.classOff.count("CAbilAttack")) && !arms(u).empty() && (s.abilOff.empty() || !s.abilOff.count("attack")) && (s.m.abilOff.empty() || !s.m.abilOff.count("attack"));

    if (a && a->kind == A_CAST) {
        Ord o = a->o;
        bool self = a->self;
        const ADef &b = adef(o.abil);
        int v = o.kind == 2 ? o.unit : 0;
        if (v && !there(v)) { audit("dropped: target gone", o.abil, u); next(); return; }
        P2 p{fl(o.x), fl(o.y)};
        double stop = b.range + d.radius;
        if (v) { place(p, v); stop += st(v).def->radius; }
        double away = v ? gap(u, v) : std::max(0.0, len(p.x - fl(x.x), p.y - fl(x.y)) - d.radius);
        if (o.kind != 0 && away > b.range + (s.castAt ? b.slop : 0) + .05) {
            if (s.castAt || (self && (away > b.scan + 1.5 || d.speed <= 0)) || !mayUse(u, b)) { audit(s.castAt ? "dropped: target left during the swing" : !mayUse(u, b) ? "dropped while walking: " + whyNot(u, b) : "dropped: target too far for itself", o.abil, u); next(); return; }
            if (v) mark(v, h.vm.str(b.marker), u, t() + .2);
            if (moveTo(u, p.x, p.y, stop - .05, dt) || !stalled(u)) return;
            audit("dropped: could not get there", o.abil, u);
            next();
            return;
        }
        if (!s.castAt) {
            if (!mayUse(u, b)) { audit("dropped in range: " + whyNot(u, b), o.abil, u); next(); return; }
            s.castAt = t() + b.prep;
            if (onAbil || !b.prepEffect.empty()) {
                Node n;
                n.caster = n.source = u; n.player = x.owner; n.target = v; n.t = p; n.abil = b.sid;
                place(n.c, u); n.s = n.c;
                if (onAbil) onAbil(o.abil, "Prep", n);
                if (!b.prepEffect.empty()) run(b.prepEffect, n);
                if (!there(u) || us[u].q.empty()) return;
            }
        }
        if (v) mark(v, h.vm.str(b.marker), u, t() + .2);
        double left = o.kind ? turn(u, p.x - fl(x.x), p.y - fl(x.y), dt) : 0;
        if (t() + EPS < us[u].castAt || (left > b.arc && d.turn > 0)) return;
        next();
        autoing = self; bool did = cast(u, o); autoing = false;
        if (did && there(u) && b.finish > 0) st(u).busy = t() + b.finish;
        return;
    }
    auto moveOff = [&](const Act &z) { const ADef &m = adef(z.o.abil); return !s.m.classOff.empty() && s.m.classOff.count(m.cls) && !s.m.abilOn.count(m.id); };
    if (a && a->kind == A_MOVE) {
        if (moveOff(*a)) { next(); return; }
        P2 p{fl(a->o.x), fl(a->o.y)};
        double stop = .1;
        if (fights && !s.beams) { strafe(u); a = us[u].q.empty() ? nullptr : &us[u].q[0]; if (!a) return; }
        if (a->o.kind == 2) { if (!there(a->o.unit)) { next(); return; } place(p, a->o.unit); stop = d.radius + st(a->o.unit).def->radius + .5; }
        if (moveTo(u, p.x, p.y, stop, dt) || stalled(u)) { if (a->o.kind != 2) next(); }
        return;
    }
    if (healing(u, dt)) return;
    if (autocast(u)) return;
    if (!there(u)) return;
    // attacking: an ordered victim first, then whatever comes into range
    int want = a && a->o.kind == 2 ? a->o.unit : 0;
    if (want && !there(want)) { next(); return; }
    if (fights) {
        if (want) s.target = want;
        else {
            bool ok = there(s.target) && canHit(u, s.target) >= 0;
            if (!ok) s.target = 0;
            if (!ok || t() >= s.look) {
                s.look = t() + tune("look", .25) - .004;
                if (!ok) s.target = acquire(u);
                else {                                             // stays on its target while it can reach it, unless something more urgent shows up
                    int w = pick(u, s.target, gap(u, s.target));
                    bool in = w >= 0 && gap(u, s.target) <= arms(u)[w].reach + .05;
                    int v = acquire(u, in ? priority(u, s.target) : tune("urgent", 1) > 0 ? priority(u, s.target) - 1 : -1000000);
                    if (v) s.target = v;
                }
            }
        }
        int v = s.target;
        double dist = v ? gap(u, v) : 0;
        int wi = v && canHit(u, v) >= 0 ? pick(u, v, dist) : -1;
        if (wi >= 0) {
            if (arms(u).size() > 1 && !s.swing) {                  // guns that do not wait for one another
                auto &l = arms(u);
                auto ready = [&](int i) { return s.cool[l[i].d->linked ? 0 : std::min<size_t>(i + 1, s.cool.size() - 1)] <= t() + EPS; };
                if (dist <= l[wi].reach + .05 && !ready(wi)) for (size_t i = 0; i < l.size(); i++) if ((int)i != wi && l[i].d->linked != l[wi].d->linked && ready((int)i) && dist <= l[i].reach + .05 && dist + .05 >= l[i].d->minRange && passes(l[i].d->f, v, u, x.owner)) { wi = (int)i; break; }
            }
            const Arm arm = arms(u)[wi];
            const WDef &w = *arm.d;
            if (dist <= arm.reach + .05) {
                if (dist + .05 < w.minRange) { s.target = 0; s.look = t() + .1; return; }
                double left = arm.turret ? 0 : turn(u, fl(h.units[v].x - x.x), fl(h.units[v].y - x.y), dt);
                double &c = s.cool[w.linked ? 0 : std::min<size_t>(wi + 1, s.cool.size() - 1)];
                bool may = true;
                if (s.keeper) { Node n; n.caster = n.source = u; n.player = x.owner; n.target = v; place(n.c, u); n.s = n.c; place(n.t, v); may = valid(w.effect, n); }       // ammunition waits for the word
                if (may && c <= t() + EPS && left <= w.arc) {
                    c = t() + std::max(.0625, (arm.period + w.early + rnd() * (w.late - w.early)) / s.rate);
                    s.swing = t() + w.point / s.rate; s.swingAt = v; s.swingWith = w.id; s.swungAt = t(); s.swingReach = arm.reach;
                }
                s.stuck = 0; s.side = 0;
                return;
            }
            if (t() + EPS < s.back || holds) return;
            augment(u, v);
            if (!there(u) || !there(v)) return;
            moveTo(u, fl(h.units[v].x), fl(h.units[v].y), d.radius + st(v).def->radius + std::max(0.0, arm.reach - .05), dt);
            sidestep(u);
            return;
        }
        if (want) { next(); return; }
    }
    if (a && a->kind == A_ATTACK && a->o.kind == 1) {
        if (moveOff(*a)) { next(); return; }
        if (t() + EPS < s.back) return;
        if (moveTo(u, fl(a->o.x), fl(a->o.y), .5, dt) || stalled(u)) next(); else sidestep(u);
    }
}
bool Battle::strafe(int u) {
    US &s = us[u];
    if (s.swing > 0) return false;
    auto &l = arms(u);
    for (size_t i = 0; i < l.size(); i++) {
        const WDef &w = *l[i].d;
        double &c = s.cool[w.linked ? 0 : std::min<size_t>(i + 1, s.cool.size() - 1)];
        if (!w.moving || !w.free || c > t() + EPS) continue;
        int v = there(s.swingAt) && canHit(u, s.swingAt) >= 0 && gap(u, s.swingAt) <= l[i].reach ? s.swingAt : t() >= s.look ? acquire(u) : 0;
        if (!v) { s.look = std::max(s.look, t() + .25); continue; }
        if (gap(u, v) > l[i].reach + .05 || !passes(w.f, v, u, h.units[u].owner)) continue;
        c = t() + std::max(.0625, (l[i].period + w.early + rnd() * (w.late - w.early)) / s.rate);
        s.swing = t() + w.point / s.rate; s.swingAt = v; s.swingWith = w.id; s.swungAt = t(); s.swingReach = l[i].reach;
        return true;
    }
    return false;
}
bool Battle::stalled(int u) {                                      // arrived as far as the crowd allows
    US &s = us[u];
    if (t() < s.progressAt) return false;
    double x = fl(h.units[u].x), y = fl(h.units[u].y);
    bool no = s.progressAt > 0 && len(x - s.progress.x, y - s.progress.y) < .15;
    s.progress = {x, y};
    s.progressAt = t() + .75;
    s.stuck = no ? s.stuck + 1 : 0;
    return s.stuck >= 4;
}
void Battle::sidestep(int u) { US &s = us[u]; if (stalled(u)) s.stuck = 0; s.side = s.stuck == 0 ? 0 : (u & 1) ? 1 : -1; }

void Battle::place(int u) {                                        // room for somebody new, measured on 1057 recorded armies: a grid as wide as its radius, nearest first, below, right, above, left
    US &s = st(u);
    if (!s.def || s.def->sep <= 0) return;
    double x = fl(h.units[u].x), y = fl(h.units[u].y), step = std::max(.1, s.def->radius);
    struct Near { double x, y, r; };
    static std::vector<Near> l;
    l.clear();
    for (int v = std::max(1, firstLive); v < (int)h.units.size(); v++) {
        auto &q = h.units[v];
        if (v == u || !q.alive || q.in) continue;
        double qx = fl(q.x), qy = fl(q.y);
        if (fabs(qx - x) > 14 || fabs(qy - y) > 14) continue;
        US &o = st(v);
        if (o.def && o.def->sep > 0 && o.def->air == s.def->air) { double r = (o.def->radius + s.def->radius) * .95; l.push_back({qx, qy, r * r - 1e-3}); }
    }
    static std::vector<std::pair<int, int>> grid;
    if (grid.empty()) {
        auto turn = [&](int a, int b) { for (int i = 0; i < 4; i++) { grid.push_back({a, b}); int c = a; a = -b; b = c; } };
        grid.push_back({0, 0});
        for (int k = 1; k <= 32; k++) { turn(0, -k); for (int j = 1; j < k; j++) { turn(j, -k); turn(k, -j); } turn(k, -k); }
        std::stable_sort(grid.begin(), grid.end(), [](const std::pair<int, int> &p, const std::pair<int, int> &q) { return p.first * p.first + p.second * p.second < q.first * q.first + q.second * q.second; });
    }
    for (auto &g : grid) {
        double px = x + g.first * step, py = y + g.second * step;
        bool ok = true;
        for (auto &q : l) if ((px - q.x) * (px - q.x) + (py - q.y) * (py - q.y) < q.r) { ok = false; break; }
        if (ok) { h.units[u].x = fx(px); h.units[u].y = fx(py); return; }
    }
}
void Battle::separate() {
    for (int u : live) {
        if (!there(u)) continue;
        US &s = us[u];
        if (!s.def || s.def->speed <= 0 || s.def->sep <= 0 || s.m.has("SuppressCollision")) continue;
        bool idle = s.q.empty() && !s.target;                       // who stands about makes room for friends only
        double x = fl(h.units[u].x), y = fl(h.units[u].y), px = 0, py = 0;
        int cx = (int)(x / CELL), cy = (int)(y / CELL);
        for (int j = std::max(0, cy - 1); j <= std::min(GH - 1, cy + 1); j++) for (int i = std::max(0, cx - 1); i <= std::min(GW - 1, cx + 1); i++) for (int v : grid[j * GW + i]) {
            if (v == u || !there(v)) continue;
            US &q = us[v];
            if (!q.def || q.def->air != s.def->air || q.def->sep <= 0 || q.m.has("SuppressCollision")) continue;
            double dx = x - fl(h.units[v].x), dy = y - fl(h.units[v].y), d = len(dx, dy), r = s.def->sep + q.def->sep;
            if (d >= r || (idle && (d >= r * .98 || h.units[v].owner != h.units[u].owner))) continue;
            double over = r - d;
            if (d < 1e-3) { double a = rnd() * 6.2832; dx = cos(a); dy = sin(a); d = 1; }       // exactly on top of each other: anywhere
            double k = over * (q.def->speed > 0 ? .25 : .6) / d;
            px += dx * k; py += dy * k;
        }
        double l = len(px, py), cap = .22;
        if (l > cap) { px *= cap / l; py *= cap / l; }
        h.units[u].x += fx(px); h.units[u].y += fx(py);
    }
}
void Battle::fresh(int u) {                                        // a slot that is used again starts clean
    if (u < (int)us.size()) us[u] = US();
    auto look = h.mainActor.find(u);
    if (look != h.mainActor.end()) { h.actors[look->second].alive = false; h.mainActor.erase(look); }
    timed.erase(u);
    kept.erase(std::remove(kept.begin(), kept.end(), u), kept.end());
    firstLive = std::min(firstLive, u);
}
void Battle::refs(const std::function<void(int32_t)> &see) {
    auto node = [&](NodeP n) { for (int k = 0; n && k < 12; n = n->up, k++) { see(n->caster); see(n->source); see(n->target); } };
    for (auto &m : missiles) { node(m.n); see(m.target); see(m.ride); }
    for (int v : kept) { see(v); if (v < (int)us.size()) see(us[v].keeper); }
    for (auto &p : persists) node(p.n);
    for (auto &m : merges) { see(m.a); see(m.b); }
    for (int u : live) { for (auto &b : us[u].b) node(b.second.from); for (auto &a : us[u].q) see(a.o.unit); see(us[u].target); see(us[u].swingAt); see(us[u].hitBy); }
}
void Battle::step(double dt) {
    if (us.size() < h.units.size()) us.resize(h.units.size() + 256);
    live.clear();
    for (auto &c : grid) c.clear();
    owners.assign(GW * GH, 0);
    eyes.clear();
    for (int u = std::max(1, firstLive); u < (int)h.units.size(); u++) {
        if (!there(u)) { if (u == firstLive) firstLive++; continue; }
        live.push_back(u);
        int cx = std::min(GW - 1, std::max(0, (int)(fl(h.units[u].x) / CELL))), cy = std::min(GH - 1, std::max(0, (int)(fl(h.units[u].y) / CELL)));
        grid[cy * GW + cx].push_back(u);
        owners[cy * GW + cx] |= 1u << (h.units[u].owner & 31);
        US &s = st(u);
        if (!s.b.empty()) { double r = s.m.get("Detect"); if (r > 0) eyes.push_back({fl(h.units[u].x), fl(h.units[u].y), r, h.units[u].owner}); }
    }
    sweep();
    stepBehaviours();
    std::vector<int> l = live;
    for (int u : l) if (there(u)) {
        if (!us[u].fitted || !us[u].makes.empty()) supply(u);
        if (there(u)) stepUnit(u, dt);
    }
    separate();
    for (size_t i = 0; i < merges.size(); i++) {
        Merge m = merges[i];
        if (there(m.a) && there(m.b) && !m.to.empty() && gap(m.a, m.b) > .25 && t() < m.since + 8) {      // first they walk up to each other
            double mx = (fl(h.units[m.a].x) + fl(h.units[m.b].x)) / 2, my = (fl(h.units[m.a].y) + fl(h.units[m.b].y)) / 2;
            moveTo(m.a, mx, my, .05, dt); moveTo(m.b, mx, my, .05, dt);
            continue;
        }
        merges.erase(merges.begin() + i--);          // then the new unit appears at once and forms, as in the replays (unit init, done 12 s later)
        if (!there(m.a) || !there(m.b) || m.to.empty()) { for (int u : {m.a, m.b}) if (there(u)) us[u].merge.clear(); continue; }
        int owner = h.units[m.a].owner, x = (h.units[m.a].x + h.units[m.b].x) / 2, y = (h.units[m.a].y + h.units[m.b].y) / 2, face = h.units[m.a].face, old = m.a;
        int u = h.makeUnit(m.to, owner, x, y, face);
        h.lastUnit = u;
        Ctx q; q.player = owner; q.unit = old; q.unit2 = u;
        h.fire(E_CREATED, q, [&](const Reg &r) { return (!r.unit || r.unit == old) && h.vm.cstr(r.s).empty(); });
        h.killUnit(m.a, 0, true); h.killUnit(m.b, 0, true);
        if (there(u) && m.time > .05) {
            US &z = st(u);
            z.builtAt = t() + m.time; z.buildFrom = t();
            Unit &q = h.units[u];
            q.prop[0] = std::max(1, q.prop[2] / 10); q.prop[8] = q.prop[10] / 10;
        }
    }
    for (size_t i = 0; i < missiles.size(); i++) {
        Missile m = missiles[i];
        if (there(m.target)) place(m.to, m.target);
        double near = there(m.target) ? st(m.target).def->radius * tune("impact", .5) : 0;
        if (fly(m, dt, near) > 0 && m.age < 20) { missiles[i] = m; if (m.ride && there(m.ride)) { h.units[m.ride].x = fx(missiles[i].p.x); h.units[m.ride].y = fx(missiles[i].p.y); us[m.ride].busy = t() + .07; } continue; }
        missiles[i].done = true;
        if (m.ride && there(m.ride)) { h.units[m.ride].x = fx(m.to.x); h.units[m.ride].y = fx(m.to.y); us[m.ride].busy = 0; }
        Node n = *m.n;
        n.up = m.n;
        n.t = m.to; n.target = there(m.target) ? m.target : 0;
        n.source = m.ride && there(m.ride) ? m.ride : 0; n.s = m.p;     // what lands is the source of the impact (the missile): a scarab's Suicide ends the scarab, not the reaver     // what lands is the source of the impact: a scarab's Suicide (SourceUnit) ends the scarab, not the reaver
        run(str("effect", m.eff, "ImpactEffect"), n);
        run(str("effect", m.eff, "FinishEffect"), n);
        if (m.ride && there(m.ride) && us[m.ride].released) h.killUnit(m.ride, m.ride, false);      // released ammunition that flew as the missile itself (a brood lord's escort) dies where it lands, by its own hand as in the replays
    }
    missiles.erase(std::remove_if(missiles.begin(), missiles.end(), [](const Missile &m) { return m.done; }), missiles.end());
    stepPersists();
}
void Battle::stepPersists() {                                      // effects that go on for a while
    for (size_t i = 0; i < persists.size(); i++) {
        for (int guard = 0; guard < 60; guard++) {
            Persist &p = persists[i];
            if (p.done) break;
            if (p.channel && !there(p.n->caster)) p.cancelled = true;
            bool out = p.cancelled;
            if (!out && p.count > 0 && p.at >= p.count) { if (p.end > t() + EPS) break; out = true; }          // all done, maybe waiting for the end
            if (!out && p.count <= 0 && !p.endless) { if (p.end <= t() + EPS) out = true; else if (p.effs.empty() || p.periods.empty()) break; }
            if (!out) {
                if (p.next > t() + EPS) break;
                int k = p.at++;
                if (!p.periods.empty()) p.next += std::max(0.0, p.periods[(k + 1) % p.periods.size()]); else p.next = t();
                if (p.count <= 0 && p.next <= t() + EPS) p.next = t() + .0625;
                Node n = *p.n;
                if (there(n.target)) place(n.t, n.target);
                if (!p.valid.empty() && !all(p.valid, n)) {
                    if (ask == "persist") { std::function<std::string(const VDef &)> why = [&](const VDef &v) -> std::string { if (v.c == VDef::COMBINE && !v.any && !v.neg) for (auto c : v.list) if (!check(*c, n)) return why(*c); return v.id; }; for (auto v : p.valid) if (!check(*v, n)) { std::string w = why(*v); w += there(n.target) ? " target " + st(n.target).def->id + " mask " + std::to_string(maskOf(n.target)) + (seen(n.target, n.player) ? " seen" : " unseen") + " p" + std::to_string(n.player) + " o" + std::to_string(h.units[n.target].owner) : " target gone"; missing["persist ended " + p.eff + ": " + w]++; break; } }
                    persists[i].cancelled = true; continue;
                }
                P2 o = p.off.empty() ? P2() : p.off[k % p.off.size()];
                if (o.x || o.y) { n.t = {n.t.x - p.dir.x * o.y - p.dir.y * o.x, n.t.y - p.dir.y * o.y + p.dir.x * o.x}; n.target = 0; }
                std::string eff = p.effs.empty() ? "" : p.effs[k % p.effs.size()];
                if (!eff.empty()) run(eff, n);
                continue;
            }
            p.done = true;
            Node n = *p.n;
            bool cancelled = p.cancelled;
            if (there(n.target)) place(n.t, n.target);
            if (p.hold && n.caster > 0 && n.caster < (int)us.size()) { int &q = p.hold == 1 ? us[n.caster].beams : us[n.caster].channels; if (q > 0) q--; }
            std::string ex = cancelled ? "" : str("effect", p.eff, "ExpireEffect"), fin = str("effect", p.eff, "FinalEffect");
            if (!ex.empty()) run(ex, n);
            if (!fin.empty()) run(fin, n);
            break;
        }
    }
    persists.erase(std::remove_if(persists.begin(), persists.end(), [](const Persist &p) { return p.done; }), persists.end());
}

// ---------------------------------------------------------------- script functions
#define N(name) h.vm.bind(#name, [this](gx::VM &v, gx::Thread &, const int32_t *a) -> int32_t { (void)v; (void)a;
#define E return 0; });
#define S(i) h.vm.cstr(a[i])
#define UOK(i) (a[i] > 0 && a[i] < (int)h.units.size())
Battle::Battle(Host &host) : h(host), grid(GW * GH) {
    owners.assign(GW * GH, 0);
    bSelf = bit("Self"); bPlayer = bit("Player"); bNeutral = bit("Neutral"); bAlly = bit("Ally"); bEnemy = bit("Enemy");
    bVisible = bit("Visible"); bDead = bit("Dead"); bHidden = bit("Hidden"); bInv = bit("Invulnerable"); bStasis = bit("Stasis"); bCloak = bit("Cloaked"); bBury = bit("Buried"); bHallu = bit("Hallucination");
    bSummon = bit("Summoned"); bUncom = bit("Uncommandable"); bPassive = bit("Passive"); bBenign = bit("Benign");
    for (int i = 0; i < NPL; i++) ally[i] = 1u << i;
    N(PlayerSetAlliance) if (a[0] >= 0 && a[0] < NPL && a[2] >= 0 && a[2] < NPL && a[1] == h.C("c_allianceIdPassive")) { if (a[3]) ally[a[0]] |= 1u << a[2]; else ally[a[0]] &= ~(1u << a[2]); } E
    N(PlayerGetAlliance) return a[0] >= 0 && a[0] < NPL && a[2] >= 0 && a[2] < NPL && (ally[a[0]] >> a[2] & 1); E
    N(UnitIssueOrder) return UOK(0) && a[1] > 0 && a[1] < (int)h.orders.size() && order(a[0], Ord(h.orders[a[1]]), a[2]); E
    N(UnitGroupIssueOrder) if (a[0] <= 0 || a[0] >= (int)h.groups.size() || a[1] <= 0 || a[1] >= (int)h.orders.size()) return 0;
        return groupOrder(h.groups[a[0]], h.orders[a[1]], a[2]); E
    N(UnitOrderCount) return UOK(0) ? (int)st(a[0]).q.size() : 0; E
    N(UnitOrder) if (!UOK(0) || a[1] < 0 || a[1] >= (int)st(a[0]).q.size()) return 0; return h.newOrder(Ord(st(a[0]).q[a[1]].o)); E
    N(UnitWeaponCount) return UOK(0) ? (int)weapons(a[0]).size() : 0; E
    N(UnitWeaponGet) if (!UOK(0)) return 0; auto l = weapons(a[0]); return a[1] >= 1 && a[1] <= (int)l.size() ? h.vm.str(l[a[1] - 1]) : 0; E
    N(UnitWeaponIsEnabled) return UOK(0) && a[1] >= 1 && a[1] <= (int)weapons(a[0]).size(); E
    N(UnitWeaponRange) if (!UOK(0)) return 0; auto l = weapons(a[0]); return a[1] >= 1 && a[1] <= (int)l.size() ? fx(arms(a[0])[a[1] - 1].reach) : 0; E
    N(UnitCanAttackTarget) if (!UOK(0) || !UOK(1)) return 0;        // a question about the weapons, also asked about neutral sample units
        uint64_t m = maskOf(a[1]) & ~(bit("Invulnerable") | bit("Uncommandable"));
        for (auto &w : weapons(a[0])) { const Filter &f = wdef(w).f; if ((m & f.req) == (f.req & ~(bit("Enemy") | bit("Player") | bit("Ally") | bit("Neutral"))) && !(m & f.exc)) return 1; } E
    N(UnitAbilityEnable) if (UOK(0)) { if (a[2]) st(a[0]).abilOff.erase(S(1)); else st(a[0]).abilOff.insert(S(1)); } E
    N(UnitAbilityGetCooldown) if (!UOK(0)) return 0; auto &m = st(a[0]).cd; auto i = m.find(adef(S(1)).key); return i == m.end() || i->second <= t() ? 0 : fx(i->second - t()); E
    N(UnitCreateEffectUnit) if (UOK(0) && UOK(2)) { Node n; n.caster = n.source = a[0]; n.player = h.units[a[0]].owner; place(n.c, a[0]); place(n.s, a[0]); n.target = a[2]; place(n.t, a[2]); run(S(1), n); } E
    N(UnitDamage) if (UOK(0) && UOK(2)) { Node n; n.caster = n.source = a[0]; n.player = h.units[a[0]].owner; place(n.c, a[0]); place(n.s, a[0]); n.target = a[2]; place(n.t, a[2]); bonus = fl(a[3]); run(S(1), n); bonus = 0; } E
    N(UnitCreateEffectPoint) if (UOK(0) && a[2] > 0 && a[2] < (int)h.points.size()) { Node n; n.caster = n.source = a[0]; n.player = h.units[a[0]].owner; place(n.c, a[0]); place(n.s, a[0]); n.t = {fl(h.points[a[2]].x), fl(h.points[a[2]].y)}; run(S(1), n); } E
    N(PlayerCreateEffectPoint) if (a[2] > 0 && a[2] < (int)h.points.size()) { Node n; n.player = a[0]; n.t = {fl(h.points[a[2]].x), fl(h.points[a[2]].y)}; n.c = n.s = n.t; run(S(1), n); } E
    N(PlayerCreateEffectUnit) if (UOK(2)) { Node n; n.player = a[0]; n.target = a[2]; place(n.t, a[2]); n.c = n.s = n.t; run(S(1), n); } E
    auto add = [this](const int32_t *a, int caster, int player) {
        auto n = std::make_shared<Node>();
        n->caster = n->source = caster > 0 ? caster : a[0]; n->player = player >= 0 ? player : n->caster > 0 && n->caster < (int)h.units.size() ? h.units[n->caster].owner : 0;
        place(n->c, n->caster); n->s = n->c;
        addBehavior(a[0], a[1], a[3], n, 0);
    };
    h.vm.bind("UnitBehaviorAdd", [add](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { add(a, a[2], -1); return 0; });
    h.vm.bind("UnitBehaviorAddPlayer", [add](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { add(a, 0, a[2]); return 0; });
    N(UnitBehaviorRemove) dropBehavior(a[0], a[1], a[2] < 0 ? -1 : a[2], false); E
    N(UnitBehaviorSetDuration) if (UOK(0)) { auto &m = st(a[0]).b; auto i = m.find(a[1]); if (i != m.end()) i->second.until = t() + fl(a[2]); } E
    N(UnitBehaviorDuration) if (!UOK(0)) return 0; auto &m = st(a[0]).b; auto i = m.find(a[1]); return i == m.end() || i->second.until > 1e17 ? 0 : fx(i->second.until - t()); E
    N(UnitBehaviorEffectUnit) if (!UOK(0)) return 0; auto &m = st(a[0]).b; auto i = m.find(a[1]); return i == m.end() || !i->second.from ? 0 : i->second.from->caster; E
    N(TechTreeUpgradeAddLevel) upgrade(a[0], S(1), a[2]); E
    N(TechTreeUpgradeCount) if (a[0] < 0 || a[0] >= NPL) return 0; auto i = level[a[0]].find(S(1)); return i == level[a[0]].end() ? 0 : i->second; E
    N(UnitSetScale) if (UOK(0)) st(a[0]).scale = fl(a[1]) / 100; E
    N(TriggerAddEventUnitDamaged) Reg r{E_DAMAGED, a[0]}; r.unit = a[1]; r.a = a[2]; r.b = a[3]; r.s = a[4]; h.regs.push_back(r); E
    N(TriggerAddEventUnitOrder) Reg r{E_ORDER, a[0]}; r.unit = a[1]; r.a = a[2]; h.regs.push_back(r); E
    N(TriggerAddEventUnitAbility) Reg r{E_ABILITY, a[0]}; r.unit = a[1]; r.a = a[2]; r.b = a[3]; h.regs.push_back(r); E
    N(EventUnitDamageAmount) return h.cur ? h.cur->c.amount : 0; E
    N(EventUnitDamageAttempted) return h.cur ? h.cur->c.attempted : 0; E
    N(EventUnitDamageSourceUnit) return h.cur ? h.cur->c.unit2 : 0; E
    N(EventUnitDamageSourcePlayer) return h.cur ? h.cur->c.dmgPlayer : -1; E
    N(EventUnitDamageEffect) return h.cur ? h.cur->c.effect : 0; E
    N(EventUnitDamageDeathCheck) return h.cur && h.cur->c.death && h.cur->c.how == a[0]; E
    N(EventUnitOrder) return h.cur ? h.cur->c.order : 0; E
}
