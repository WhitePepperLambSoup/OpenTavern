// Battle rules, second half: reading the data, conditions, behaviours, effects, damage, upgrades.
// Every number comes from the game data the Host has loaded; nothing about a particular unit is written here.
#include "battle.h"
#include <algorithm>
#include <cmath>
#include <cstring>

using gx::fl;
using gx::fx;
static const double EPS = .004;                                    // steps are whole milliseconds, game time is not

// ---------------------------------------------------------------- data access
const std::string &Battle::str(const char *kind, const std::string &id, const std::string &path) {
    auto &c = strCache[std::string(kind) + "|" + id + "|" + path];
    if (!c.first) {
        c.first = true;
        std::string v = h.cat.field(kind, id, path);
        for (size_t p; (p = v.find("##id##")) != std::string::npos; ) v.replace(p, 6, id);
        auto &d = strCache[std::string(kind) + "|" + id + "|" + path];
        d = {true, v};
        return d.second;
    }
    return c.second;
}
double Battle::num(const char *kind, const std::string &id, const std::string &path, double def, int player) {
    const std::string &s = str(kind, id, path);
    double v = s.empty() ? def : atof(s.c_str());
    if (player >= 0 && player < NPL && !up[player].empty()) {
        auto i = up[player].find(std::string(kind) + "|" + id + "|" + path);
        if (i != up[player].end()) v += i->second;
    }
    return v;
}
bool Battle::flag(const char *kind, const std::string &id, const std::string &path) { return str(kind, id, path) == "1"; }
const std::vector<const Xml *> &Battle::list(const char *kind, const std::string &id, const char *field) {
    std::string key = std::string(kind) + "|" + id + "|" + field;
    auto i = listCache.find(key);
    if (i != listCache.end()) return i->second;
    return listCache[key] = h.cat.list(kind, id, field);
}
const std::vector<std::string> &Battle::names(const char *kind, const std::string &id, const char *field) {
    std::string key = std::string(kind) + "|" + id + "|" + field;
    auto i = nameCache.find(key);
    if (i != nameCache.end()) return i->second;
    std::vector<std::string> o;
    for (auto x : h.cat.list(kind, id, field)) {
        std::string v = val(x);
        for (size_t p; (p = v.find("##id##")) != std::string::npos; ) v.replace(p, 6, id);
        if (!v.empty()) o.push_back(v);
    }
    return nameCache[key] = o;
}
Loc Battle::locOf(const std::string &w, const std::string &eff) {
    Loc l;
    l.eff = eff;
    l.who = !w.compare(0, 6, "Caster") ? 0 : !w.compare(0, 6, "Source") ? 1 : !w.compare(0, 6, "Origin") || !w.compare(0, 5, "Outer") ? 2 : w == "Unknown" ? 4 : 3;
    l.point = w.size() > 5 && !w.compare(w.size() - 5, 5, "Point") && w.find("OrPoint") == std::string::npos;
    return l;
}
const Loc &Battle::loc(const char *kind, const std::string &id, const char *field, const char *def) {
    std::string key = std::string(kind) + "|" + id + "|" + field;
    auto i = locCache.find(key);
    if (i != locCache.end()) return i->second;
    std::string f = field;
    return locCache[key] = locOf(str(kind, id, f + ".Value", def), str(kind, id, f + ".Effect"));
}
const Conds &Battle::conds(const char *kind, const std::string &id, const char *field) {
    std::string key = std::string(kind) + "|" + id + "|" + field;
    auto i = condCache.find(key);
    if (i != condCache.end()) return i->second;
    Conds o;
    for (auto &n : names(kind, id, field)) if (h.cat.find("validator", n)) o.push_back(&vdef(n));
    return condCache[key] = o;
}
uint64_t Battle::bit(const std::string &n) {
    auto i = bits.find(n);
    if (i != bits.end()) return i->second;
    uint64_t b = bits.size() < 63 ? 1ull << bits.size() : 0;
    return bits[n] = b;
}
Filter Battle::filter(const std::string &s) {
    auto i = filterCache.find(s);
    if (i != filterCache.end()) return i->second;
    Filter f;
    size_t c = s.find(';');
    for (auto &n : split(s.substr(0, c), ',')) if (n != "-") f.req |= bit(n);
    if (c != std::string::npos) for (auto &n : split(s.substr(c + 1), ',')) if (n != "-") f.exc |= bit(n);
    return filterCache[s] = f;
}

const UDef &Battle::udef(const std::string &id) {
    auto i = udefs.find(id);
    if (i != udefs.end()) return i->second;
    UDef d;
    d.id = id;
    d.speed = num("unit", id, "Speed");
    d.accel = num("unit", id, "Acceleration", 1000);
    d.turn = num("unit", id, "TurningRate", 720);
    d.turnStill = num("unit", id, "StationaryTurningRate", d.turn);
    d.response = str("unit", id, "Response", "Acquire");
    d.radius = num("unit", id, "Radius", .375);
    d.sep = num("unit", id, "SeparationRadius", d.radius);
    d.air = flag("unit", id, "PlaneArray[Air]") && !flag("unit", id, "PlaneArray[Ground]");
    d.height = num("unit", id, "Height");
    d.priority = (int)num("unit", id, "AttackTargetPriority");
    d.shieldDelay = num("unit", id, "ShieldRegenDelay");
    for (const char *a : {"Light", "Armored", "Biological", "Robotic", "Mechanical", "Psionic", "Massive", "Structure", "Hover", "Heroic", "Summoned"})
        if (flag("unit", id, std::string("Attributes[") + a + "]")) { d.mask |= bit(a); d.attrs.push_back(a); }
    for (const char *a : {"Worker", "Destructible", "Invulnerable", "Uncommandable", "Untargetable", "NoDraw", "Missile", "Benign", "Passive"})
        if (flag("unit", id, std::string("FlagArray[") + a + "]")) { d.mask |= bit(a); if (!strcmp(a, "Untargetable")) d.untargetable = true; if (!strcmp(a, "Invulnerable")) d.invulnerable = true; }
    d.mask |= bit(d.air ? "Air" : "Ground") | bit("Visible");
    if (num("unit", id, "ShieldsMax") > 0) d.mask |= bit("HasShields") | bit("CanHaveShields");
    if (num("unit", id, "EnergyMax") > 0) d.mask |= bit("HasEnergy") | bit("CanHaveEnergy");
    for (auto x : h.cat.list("unit", id, "WeaponArray")) if (auto l = x->get("Link")) if (!l->empty() && h.cat.find("weapon", *l)) {
        d.weapons.push_back(*l);
        auto tu = x->get("Turret");
        d.turret.push_back(tu && !tu->empty());
    }
    for (auto x : h.cat.list("unit", id, "BehaviorArray")) if (auto l = x->get("Link")) if (!l->empty() && h.cat.find("behavior", *l)) d.innate.push_back(*l);
    for (auto x : h.cat.list("unit", id, "AbilArray")) if (auto l = x->get("Link")) if (!l->empty()) d.abils.push_back(*l);
    return udefs[id] = d;
}
const WDef &Battle::wdef(const std::string &id) {
    auto i = wdefs.find(id);
    if (i != wdefs.end()) return i->second;
    WDef d;
    d.id = id;
    d.effect = str("weapon", id, "Effect", id.c_str());
    d.period = num("weapon", id, "Period", .8332);
    d.point = num("weapon", id, "DamagePoint", .167);
    d.back = num("weapon", id, "Backswing", .5);
    d.range = num("weapon", id, "Range", 5);
    d.minRange = num("weapon", id, "MinimumRange");
    d.scan = std::max(num("weapon", id, "MinScanRange", 5), d.range + .5);
    d.early = num("weapon", id, "RandomDelayMin", -.0625);
    d.late = num("weapon", id, "RandomDelayMax", .125);
    d.arc = std::max(num("weapon", id, "Arc") / 2, num("weapon", id, "ArcSlop", 11.25));
    d.slop = num("weapon", id, "RangeSlop", 1);
    d.f = filter(str("weapon", id, "TargetFilters"));
    d.acq = filter(str("weapon", id, "AcquireFilters"));
    d.hidden = flag("weapon", id, "Options[Disabled]");
    d.melee = flag("weapon", id, "Options[Melee]");
    d.linked = str("weapon", id, "Options[LinkedCooldown]") != "0";
    d.moving = str("weapon", id, "AllowedMovement") == "Moving";
    d.free = str("weapon", id, "Options[OnlyFireWhileInAttackOrder]", "1") == "0";
    d.once = flag("weapon", id, "Marker.MatchFlags[Id]");
    { const std::string &by = str("weapon", id, "AcquirePrioritization"); d.sort = by == "ByAngle" ? 1 : by == "ByDistanceFromTarget" ? 2 : 0; }
    d.anyThreat = flag("weapon", id, "Options[IgnoreThreat]");
    return wdefs[id] = d;
}
const BDef &Battle::bdef(const std::string &id) {
    auto i = bdefs.find(id);
    if (i != bdefs.end()) return i->second;
    BDef d;
    auto e = h.cat.find("behavior", id);
    d.known = e != nullptr;
    d.buff = e && e->cls == "CBehaviorBuff";
    if (e && !d.buff) missing["behaviour type " + e->cls + (ask == "ids" ? " " + id : "")]++;
    d.perCaster = num("behavior", id, "MaxStackCountPerCaster") > 0;
    d.stack = std::max(1, (int)num("behavior", id, "MaxStackCount", 1));
    d.duration = num("behavior", id, "Duration");
    d.durationMore = num("behavior", id, "DurationRandomMax");
    for (auto x : h.cat.list("behavior", id, "Duration")) { auto a = attrStr(x, "AccumulatorArray"); if (a.find("AttackCooldown") != std::string::npos) d.paced = true; }
    d.period = num("behavior", id, "Period");
    d.periods = (int)num("behavior", id, "PeriodCount");
    d.initial = str("behavior", id, "InitialEffect"); d.periodic = str("behavior", id, "PeriodicEffect");
    d.expire = str("behavior", id, "ExpireEffect"); d.final = str("behavior", id, "FinalEffect");
    d.needs = str("behavior", id, "Requirements");
    for (auto m : h.cat.list("behavior", id, "Modification")) {
        auto take = [&](const std::string &n, const std::string &ix, const std::string &v) {
            double x = atof(v.c_str());
            if (n == "StateFlags" || n == "ModifyFlags") { if (v == "1") d.flags.insert(ix); else d.flags.erase(ix); }
            else if (n == "WeaponDisableArray") d.weaponOff.push_back(v);
            else if (n == "WeaponEnableArray") d.weaponOn.push_back(v);
            else if (n == "WeaponArray") d.weaponAdd.push_back(v);
            else if (n == "AbilLinkDisableArray") d.abilOff.push_back(v);
            else if (n == "AbilLinkEnableArray") d.abilOn.push_back(v);
            else if (n == "BehaviorLinkDisableArray") d.behOff.push_back(h.vm.str(v));
            else if (n == "AbilClassDisableArray") { if (v != "0") d.classOff.insert(ix.empty() ? v : ix); else d.classOff.erase(ix); }
            else if (n == "DamageDealtFraction" || n == "DamageTakenFraction" || n == "DamageDealtUnscaled" || n == "DamageDealtScaled" || n == "DamageDealtMaximum" || n == "DamageTakenMaximum" || n == "UnifiedDamageTakenFraction" || n == "DamageDealtAttributeScaled" || n == "VitalMaxArray" || n == "VitalMaxFractionArray" || n == "VitalMaxAdditiveMultiplierArray" || n == "VitalRegenArray" || n == "VitalRegenMultiplier")
                d.n[n + "." + (ix == "0" || ix.empty() ? (n[0] == 'V' ? "Life" : "Spell") : ix)] += x;
            else if (n == "DeathResponse") return;
            else if (n == "MoveSpeedMultiplier" || n == "AttackSpeedMultiplier" || n == "TimeScale" || n == "LifeArmorMultiplier") { auto o = d.n.find(n); if (o == d.n.end()) d.n[n] = x; else o->second = x; }
            else d.n[n] += x;
        };
        for (auto &a : m->attr) if (a.first != "index" && a.first != "removed") take(a.first, "", a.second);
        for (auto &k : m->kids) {
            auto ix = k.get("index");
            if (k.name == "DeathResponse") {
                std::string ef = attrStr(&k, "Effect"), ch = attrStr(&k, "Chance");
                if (!ef.empty()) d.death = ef;
                if (!ch.empty()) d.deathChance = atof(ch.c_str());
                continue;
            }
            take(k.name, ix ? *ix : "", val(&k));
        }
    }
    for (auto r : h.cat.list("behavior", id, "DamageResponse")) {
        d.response = true;
        auto n = [&](const char *f, double &to) { auto s = attrStr(r, f); if (!s.empty()) to = atof(s.c_str()); };
        double fatal = d.fatal;
        n("Chance", d.chance); n("ModifyFraction", d.modFraction); n("ModifyAmount", d.modAmount); n("ModifyLimit", d.modLimit);
        n("ClampMaximum", d.clampMax); n("ClampMinimum", d.clampMin); n("Minimum", d.minimum); n("Fatal", fatal);
        d.fatal = fatal != 0;
        auto s = attrStr(r, "Handled"); if (!s.empty()) d.handled = s;
        s = attrStr(r, "Location"); if (s.empty()) if (auto l = kid(r, "Location")) if (auto v = l->get("Value")) s = *v;
        if (!s.empty()) d.attacker = s == "Attacker";
        s = attrStr(r, "TargetFilters"); if (!s.empty()) d.who = filter(s);
        for (auto &k : r->kids) {
            if (k.name == "Kind") { if (auto ix = k.get("index")) { if (val(&k) == "1") d.kindOff.erase(*ix); else d.kindOff.insert(*ix); } }
            else if (k.name == "RequireEffectArray") d.effOnly.push_back(val(&k));
            else if (k.name == "ExcludeEffectArray") d.effNot.push_back(val(&k));
            else if (k.name == "Cost") if (auto c = kid(&k, "Cooldown")) { d.cool = attrNum(c, "TimeUse", d.cool); d.coolKey = attrStr(c, "Link"); }
        }
    }
    if (d.coolKey.empty()) d.coolKey = "Behavior/" + id;
    auto &o = bdefs[id] = d;
    o.disable = conds("behavior", id, "DisableValidatorArray");
    o.remove = conds("behavior", id, "RemoveValidatorArray");
    return o;
}

// ---------------------------------------------------------------- relations and filters
bool Battle::allied(int a, int b) const { return a == b || (a >= 0 && a < NPL && b >= 0 && b < NPL && (ally[a] >> b & 1)); }
bool Battle::enemies(int a, int b) const { return a > 0 && b > 0 && !allied(a, b); }
US &Battle::st(int u) {
    if (us.size() < h.units.size()) us.resize(h.units.size() + 64);
    US &s = us[u];
    if (!s.def || s.type != h.units[u].type) {
        s.type = h.units[u].type;
        s.def = &udef(h.vm.cstr(s.type));
        s.cool.assign(s.def->weapons.size() + 8, 0);
        s.fitted = false;
        s.dirty = true;
    }
    return s;
}
bool Battle::there(int u) const { return u > 0 && u < (int)h.units.size() && h.units[u].alive && !h.units[u].removed && !h.units[u].in; }
uint64_t Battle::maskOf(int u) {
    US &s = st(u);
    Unit &x = h.units[u];
    uint64_t m = s.def->mask;
    if (!x.alive) m |= bDead;
    if (x.stateOn.count(10)) m |= bHidden;
    if (x.stateOn.count(8) || s.m.has("Invulnerable")) m |= bInv;
    if (!s.m.flags.empty()) {
        if (s.m.has("Stasis")) m |= bStasis;
        if (s.m.has("Cloak")) m |= bCloak;
        if (s.m.has("Bury")) m |= bBury;
        if (s.m.has("Hallucination")) m |= bHallu;
        if (s.m.has("Summoned")) m |= bSummon;
        if (s.m.has("Uncommandable")) m |= bUncom;
        if (s.m.has("Passive")) m |= bPassive;
        if (s.m.has("Benign")) m |= bBenign;
    }
    return m;
}
bool Battle::seen(int v, int player) {                              // cloaked and buried units show only near an enemy detector
    if (allied(player, h.units[v].owner)) return true;
    double x = fl(h.units[v].x), y = fl(h.units[v].y), r = st(v).def->radius;
    for (auto &e : eyes) if (allied(e.owner, player) && len(e.x - x, e.y - y) <= e.r + r) return true;
    return false;
}
bool Battle::passes(const Filter &f, int u, int caster, int player) {
    if (u <= 0 || u >= (int)h.units.size()) return false;
    uint64_t m = maskOf(u);
    int o = h.units[u].owner;
    if (u == caster) m |= bSelf;
    if (o == player) m |= bPlayer;
    else if (o == 0) m |= bNeutral;
    else if (allied(player, o)) m |= bAlly;
    else m |= bEnemy;
    if ((m & (bCloak | bBury)) && !seen(u, player)) m &= ~bVisible;
    return (m & f.req) == f.req && !(m & f.exc);
}

// ---------------------------------------------------------------- behaviours
void Battle::recompute(int u) {
    US &s = st(u);
    Unit &x = h.units[u];
    Mods m;
    static std::set<int32_t> banned;
    banned.clear();
    for (auto &b : s.b) if (!b.second.off) for (int32_t o : b.second.def->behOff) banned.insert(o);
    for (auto &b : s.b) {
        const BDef &d = *b.second.def;
        if (b.second.off || (!banned.empty() && banned.count(b.first))) continue;
        int n = b.second.count;
        for (auto &f : d.flags) m.set(f);
        for (auto &k : d.n) {
            bool mul = k.first == "MoveSpeedMultiplier" || k.first == "AttackSpeedMultiplier" || k.first == "TimeScale" || k.first == "LifeArmorMultiplier" || k.first == "ShieldArmorMultiplier" || !k.first.compare(0, 20, "VitalRegenMultiplier") || k.first == "HealDealtMultiplier" || k.first == "AccelerationMultiplier";
            auto i = m.n.find(k.first);
            if (mul) { double v = pow(k.second, n); if (i == m.n.end()) m.n[k.first] = v; else i->second *= v; }
            else if (k.first == "MoveSpeedMaximum" || !k.first.compare(0, 18, "DamageDealtMaximum") || !k.first.compare(0, 18, "DamageTakenMaximum")) { if (i == m.n.end()) m.n[k.first] = k.second; else i->second = std::min(i->second, k.second); }
            else m.n[k.first] += k.second * n;
        }
        for (auto &w : d.weaponOff) m.weaponOff.insert(w);
        for (auto &w : d.weaponOn) m.weaponOn.insert(w);
        for (auto &w : d.weaponAdd) m.weaponAdd.push_back(w);
        for (auto &w : d.abilOff) m.abilOff.insert(w);
        for (auto &w : d.abilOn) m.abilOn.insert(w);
        for (auto &w : d.classOff) m.classOff.insert(w);
        if (d.response) m.response.push_back(b.first);
        if (!d.death.empty()) m.death.push_back({d.death, d.deathChance});
    }
    const char *vit[3] = {"Life", "Energy", "Shields"};
    for (int v = 0; v < 3; v++) {                                  // changes to the maximum carry the current value along
        int at = v * 4;
        std::string n = vit[v];
        double base = fl(x.prop[at + 2]) - s.maxAdd[v];
        double add = m.get("VitalMaxArray." + n) + base * (m.get("VitalMaxFractionArray." + n) + m.get("VitalMaxAdditiveMultiplierArray." + n));
        if (fabs(add - s.maxAdd[v]) > 1e-3) {
            double was = fl(x.prop[at + 2]), now = base + add;
            x.prop[at + 2] = fx(now);
            if (x.alive) x.prop[at] = was > 0 ? fx(std::max(v ? 0.0 : .01, fl(x.prop[at]) * now / was)) : x.prop[at];
            s.maxAdd[v] = add;
        }
    }
    s.m = std::move(m);
    s.dirty = false;
    s.arms.clear();
    auto arm = [&](const std::string &w, bool turret) {
        const WDef &d = wdef(w);
        double r = num("weapon", w, "Range", 5, x.owner) + (d.melee ? 0 : s.m.get("RangedWeaponRange")) + s.m.get("WeaponRange");
        if (!d.melee) r = std::max(r, .1);                          // blinded: only what stands right in front of it
        s.arms.push_back({&d, r, num("weapon", w, "Period", .8332, x.owner), turret});
    };
    for (size_t i = 0; i < s.def->weapons.size(); i++) { auto &w = s.def->weapons[i]; if (!s.m.weaponOff.count(w) && (!wdef(w).hidden || s.m.weaponOn.count(w))) arm(w, s.def->turret[i]); }
    for (auto &w : s.m.weaponAdd) if (h.cat.find("weapon", w) && !s.m.weaponOff.count(w) && (!wdef(w).hidden || s.m.weaponOn.count(w))) arm(w, false);
    s.pace = upgraded("unit", s.def->id, "Speed", x.owner) + s.m.get("MoveSpeedBonus");
    s.regen[0] = (num("unit", s.def->id, "LifeRegenRate", 0, x.owner) + s.m.get("VitalRegenArray.Life")) * s.m.get("VitalRegenMultiplier.Life", 1);
    s.regen[1] = (num("unit", s.def->id, "EnergyRegenRate", 0, x.owner) + s.m.get("VitalRegenArray.Energy")) * s.m.get("VitalRegenMultiplier.Energy", 1);
    s.regen[2] = (num("unit", s.def->id, "ShieldRegenRate", 0, x.owner) + s.m.get("VitalRegenArray.Shields")) * s.m.get("VitalRegenMultiplier.Shields", 1);
    s.rate = std::max(.25, s.m.get("AttackSpeedMultiplier", 1) * (1 + s.m.get("AdditiveAttackSpeedFactor")) * s.m.get("TimeScale", 1));
}
void Battle::changed(int u, int32_t b, int count, int kind) {
    Ctx c;
    c.unit = u; c.player = h.units[u].owner; c.behavior = b; c.amount = count;
    if (onBehavior && kind < 2) onBehavior(u, b, !kind);
    h.fire(E_BEHAVIOR, c, [&](const Reg &r) { return (!r.unit || r.unit == u) && (!r.s || h.vm.cstr(r.s).empty() || r.s == b) && (r.a == -1 || r.a == kind); });
}
void Battle::innate(int u) { for (auto &b : st(u).def->innate) addBehavior(u, h.vm.str(b), 1, nullptr, 0); }
void Battle::addBehavior(int u, int32_t b, int n, const NodeP &from, double duration) {
    if (u <= 0 || u >= (int)h.units.size() || n <= 0 || h.units[u].removed) return;
    std::string name = h.vm.cstr(b);
    if (name.empty()) return;
    const BDef &d = bdef(name);
    bool fresh, off = false;
    double life = duration > 0 ? duration : d.duration;
    if (d.durationMore > 0) life += rnd() * d.durationMore;
    if (d.paced && from && there(from->caster)) life /= rateOf(from->caster);
    if (!st(u).b.count(b) && (!d.disable.empty() || !d.needs.empty())) {
        Node k = here(from, u);
        off = !all(d.disable, k) || !metAt(u, d.needs);
    }
    {
        US &s = st(u);
        auto i = s.b.find(b);
        fresh = i == s.b.end();
        BInst &q = s.b[b];
        if (fresh) { q.def = &d; q.start = t(); q.count = 0; q.off = off; q.nextPeriod = d.period > 0 ? t() + d.period : 1e18; q.left = d.periods > 0 ? d.periods : 1 << 30; }
        q.count = d.perCaster ? 1 : std::min(d.stack, q.count + n);
        q.until = life > 0 ? t() + life : 1e18;
        q.from = from;
        q.used = 0;
        if (d.perCaster && from) s.own[{b, from->caster}] = q.until;
        h.units[u].beh[b] = q.count;
        s.dirty = true;
    }
    if (fresh) timed.insert(u);
    changed(u, b, n, fresh ? 0 : 3);
    if (there(u) && !d.initial.empty() && fresh && !off) runOn(d.initial, from, u);
    else if (there(u) && !fresh) { auto &re = str("behavior", name, "RefreshEffect"); if (!re.empty()) runOn(re, from, u); }
}
void Battle::dropBehavior(int u, int32_t b, int n, bool expired) {
    if (u <= 0 || u >= (int)h.units.size()) return;
    NodeP from;
    const BDef *d;
    bool gone;
    {
        US &s = st(u);
        auto i = s.b.find(b);
        if (i == s.b.end()) { h.units[u].beh.erase(b); return; }
        from = i->second.from; d = i->second.def;
        gone = n < 0 || i->second.count <= n;
        if (gone) { s.b.erase(i); h.units[u].beh.erase(b); }
        else { i->second.count -= n; h.units[u].beh[b] = i->second.count; }
        s.dirty = true;
    }
    changed(u, b, n, gone ? 1 : 4);
    if (gone && there(u)) {
        if (expired && !d->expire.empty()) runOn(d->expire, from, u);
        if (!d->final.empty()) runOn(d->final, from, u);
    }
}
void Battle::stepBehaviours() {
    std::vector<int> l(timed.begin(), timed.end());
    static std::vector<int32_t> ids;
    for (int u : l) {
        if (u >= (int)h.units.size() || !h.units[u].alive || st(u).b.empty()) { timed.erase(u); continue; }
        ids.clear();
        for (auto &b : us[u].b) ids.push_back(b.first);
        for (size_t k = 0; k < ids.size(); k++) {
            int32_t id = ids[k];
            auto find = [&]() -> BInst * { auto i = us[u].b.find(id); return i == us[u].b.end() ? nullptr : &i->second; };
            BInst *q = find();
            if (!q) continue;
            const BDef &d = *q->def;
            if (!d.remove.empty() || !d.disable.empty() || !d.needs.empty()) {
                Node n = here(q->from, u);
                if (!all(d.remove, n)) { dropBehavior(u, id, -1, false); continue; }
                bool on = metAt(u, d.needs) && all(d.disable, n);
                if (!(q = find())) continue;
                if (q->off == on) { q->off = !on; us[u].dirty = true; }
            }
            if (!q->off && q->nextPeriod <= t() + EPS && q->left > 0) {
                q->nextPeriod += std::max(d.period, .0625);
                int left = --q->left;
                if (!d.periodic.empty()) { std::vector<int32_t> keep = ids; runOn(d.periodic, q->from, u); ids = keep; }
                if (left <= 0) { dropBehavior(u, id, -1, true); continue; }
                if (!(q = find())) continue;
            }
            if (q->until <= t() + EPS) { std::vector<int32_t> keep = ids; dropBehavior(u, id, -1, true); ids = keep; }
            if (!h.units[u].alive) break;
        }
    }
}

// ---------------------------------------------------------------- where an effect happens
Node Battle::here(const NodeP &from, int u) {
    Node n;
    if (from) { n = *from; n.up = from; n.weapon = false; n.abil = 0; }
    else { n.caster = u; n.player = h.units[u].owner; place(n.c, u); }
    n.source = u;                                                  // what a behaviour starts comes from the unit that has it
    place(n.s, u);
    n.target = u;
    place(n.t, u);
    return n;
}
void Battle::place(P2 &p, int u) { if (u > 0 && u < (int)h.units.size()) { p.x = fl(h.units[u].x); p.y = fl(h.units[u].y); } }
Where Battle::where(const Node &n0, const Loc &l) {
    const Node *n = &n0;
    Where w;
    if (l.who == 4) return w;
    if (!l.eff.empty()) {
        const Node *q = n;
        while (q && q->eff != l.eff) q = q->up.get();
        if (q) n = q;
    }
    auto set = [&](int u, const P2 &p) { w.unit = u; w.p = p; if (u > 0 && there(u)) place(w.p, u); };
    if (l.who == 0) set(n->caster, n->c);
    else if (l.who == 1) set(n->source, n->s);
    else if (l.who == 2) { while (n->up) n = n->up.get(); set(n->caster, n->c); }
    else set(n->target, n->t);
    if (l.point) w.unit = 0;
    return w;
}

// ---------------------------------------------------------------- conditions and requirements
static bool compare(const std::string &op, double a, double b) {
    if (op == "LT") return a < b - 1e-6; if (op == "LE") return a <= b + 1e-6; if (op == "GT") return a > b + 1e-6; if (op == "GE") return a >= b - 1e-6;
    if (op == "NE") return fabs(a - b) >= 1e-4;
    return fabs(a - b) < 1e-4;
}
double Battle::require(const std::string &node, int player, int depth) {
    auto e = h.cat.find("requirementnode", node);
    if (!e || depth > 12) return 0;
    auto &ops = list("requirementnode", node, "OperandArray");
    auto op = [&](size_t i) { return i < ops.size() ? require(val(ops[i]), player, depth + 1) : 0.0; };
    const std::string &c = e->cls;
    if (c == "CRequirementConst") return num("requirementnode", node, "Value");
    if (c == "CRequirementAnd") { for (size_t i = 0; i < ops.size(); i++) if (!op(i)) return 0; return 1; }
    if (c == "CRequirementOr") { for (size_t i = 0; i < ops.size(); i++) if (op(i)) return 1; return 0; }
    if (c == "CRequirementNot") return !op(0);
    if (c == "CRequirementOdd") return (int)op(0) & 1;
    if (c == "CRequirementEq") return op(0) == op(1);
    if (c == "CRequirementNE") return op(0) != op(1);
    if (c == "CRequirementLT") return op(0) < op(1);
    if (c == "CRequirementLTE") return op(0) <= op(1);
    if (c == "CRequirementGT") return op(0) > op(1);
    if (c == "CRequirementGTE") return op(0) >= op(1);
    if (c == "CRequirementSum") { double s = 0; for (size_t i = 0; i < ops.size(); i++) s += op(i); return s; }
    const std::string &link = str("requirementnode", node, "Count.Link");
    if (c == "CRequirementCountUpgrade") { auto i = level[player & 15].find(link); return i == level[player & 15].end() ? 0 : i->second; }
    if (c == "CRequirementCountUnit" && reqUnit > 0 && reqUnit < (int)us.size() && str("requirementnode", node, "Count.State").find("AtUnit") != std::string::npos) {      // ammunition this unit carries, such as a reaver's scarabs
        const std::string &state = str("requirementnode", node, "Count.State");
        int n = 0;
        for (auto &m : us[reqUnit].makes) if (m.d->unit == link) {
            for (int v : m.units) n += v < (int)h.units.size() && h.units[v].alive && us[v].keeper == reqUnit && !us[v].released;
            if (state.find("Queued") != std::string::npos && m.due > 0) n++;
        }
        return n;
    }
    if (c == "CRequirementCountUnit") { int n = 0; for (int u : live) n += h.units[u].owner == player && h.vm.cstr(h.units[u].type) == link; return n; }
    if (c == "CRequirementCountBehavior" && reqUnit > 0 && reqUnit < (int)us.size() && str("requirementnode", node, "Count.State").find("AtUnit") != std::string::npos) {      // on this unit only: a cyclone may lock on while another of its owner's is locked on
        auto i = h.units[reqUnit].beh.find(h.vm.str(link));
        return i == h.units[reqUnit].beh.end() ? 0 : i->second;
    }
    if (c == "CRequirementCountBehavior") { int n = 0; int32_t b = h.vm.str(link); for (int u : live) if (h.units[u].owner == player) { auto i = h.units[u].beh.find(b); if (i != h.units[u].beh.end()) n += i->second; } return n; }
    missing["requirement " + c]++;
    return 0;
}
bool Battle::perUnit(const std::string &node, int depth) {
    auto e = node.empty() || depth > 12 ? nullptr : h.cat.find("requirementnode", node);
    if (!e) return false;
    if (str("requirementnode", node, "Count.State").find("AtUnit") != std::string::npos) return true;
    for (auto x : list("requirementnode", node, "OperandArray")) if (perUnit(val(x), depth + 1)) return true;
    return false;
}
bool Battle::met(int player, const std::string &req) {
    if (req.empty()) return true;
    if (reqUnit) {
        auto pu = perUnitReq.find(req);
        if (pu == perUnitReq.end()) pu = perUnitReq.emplace(req, perUnit(str("requirement", req, "NodeArray[Use]")) || perUnit(str("requirement", req, "NodeArray[Show]"))).first;
        if (pu->second) { const std::string node = str("requirement", req, "NodeArray[Use]"), see = str("requirement", req, "NodeArray[Show]"); return (node.empty() || require(node, player) != 0) && (see.empty() || require(see, player) != 0); }      // about one unit: not kept
    }
    auto &a = allow[{player, req}];
    if (a.first <= t()) {
        const std::string node = str("requirement", req, "NodeArray[Use]"), see = str("requirement", req, "NodeArray[Show]");
        bool r = (node.empty() || require(node, player) != 0) && (see.empty() || require(see, player) != 0);
        auto &b = allow[{player, req}];
        b = {t() + 1, r};
        return r;
    }
    return a.second;
}
const VDef &Battle::vdef(const std::string &id) {
    auto i = vdefs.find(id);
    if (i != vdefs.end()) return i->second;
    VDef &d = vdefs[id];                                            // stays where it is, so that conditions may refer to one another
    d.id = id;
    auto e = h.cat.find("validator", id);
    if (!e) return d;
    const std::string c = e->cls.substr(10);                        // after "CValidator"
    auto s = [&](const char *f, const char *def = "") { return str("validator", id, f, def); };
    d.neg = s("Negate") == "1";
    d.find = s("Find", "0") != "0";
    d.v = num("validator", id, "Value");
    d.op = s("Compare", c == "UnitCompareVital" || c == "UnitCompareVitality" ? "GE" : c == "LocationCompareRange" ? "LE" : "EQ");
    d.u = loc("validator", id, "WhichUnit", "Target");
    d.w = loc("validator", id, "OtherUnit", "Unknown");
    if (c == "Combine") { d.c = VDef::COMBINE; d.any = s("Type", "Or") == "Or"; d.list = conds("validator", id, "CombineArray"); }
    else if (c == "UnitCompareBehaviorCount") { d.c = VDef::COUNT; d.beh = h.vm.str(s("Behavior")); d.mine = s("RequireCasterUnit.Value", "Unknown") == "Caster"; }
    else if (c == "UnitType") { d.c = VDef::TYPE; d.a = s("Value"); d.find = s("Find", "1") != "0"; }
    else if (c == "UnitFilters") { d.c = VDef::FILTERS; d.f = filter(s("Filters")); }
    else if (c == "UnitCompareVital") { d.c = VDef::VITAL; d.a = s("Vital", "Life"); d.b = s("Type", "Current"); }
    else if (c == "LocationCompareRange") { d.c = VDef::RANGE; d.u = loc("validator", id, "WhichLocation", "TargetPoint"); d.w = loc("validator", id, "Value", "CasterUnitOrPoint"); d.v = num("validator", id, "Range"); d.any = s("IncludeRadius") != "0"; }
    else if (c == "PlayerRequirement") { d.c = VDef::REQUIRE; d.a = s("Value"); d.find = s("Find", "0") != "0"; }      // Find is off unless set: NotHotSExplosiveGlaive, DontHave..., ScarabNotArmed (launch while armed) all leave it out
    else if (c == "UnitMover") { d.c = VDef::MOVER; d.a = s("Value"); }
    else if (c == "UnitFlying") { d.c = VDef::FILTERS; d.f = filter(s("Find", "1") != "0" ? "Air;-" : "-;Air"); }
    else if (c == "UnitBehaviorState") { d.c = VDef::STATE; d.a = s("BehaviorState"); }
    else if (c == "UnitCompareMarkerCount") { d.c = VDef::MARKER; d.a = s("MarkerLink"); }
    else if (c == "UnitOrderQueue" || c == "UnitOrder") { d.c = VDef::QUEUE; d.u = loc("validator", id, "WhichUnit", "Caster"); d.w = loc("validator", id, "Target", "Unknown"); d.a = s("AbilLink"); d.b = s("AbilCmdIndex"); d.find = s("Find", "1") != "0"; d.queued = s("Queued") == "1"; }
    else if (c == "UnitCompareOrderCount") { d.c = VDef::ORDERS; d.u = loc("validator", id, "WhichUnit", "Caster"); d.a = s("AbilLink"); d.v = num("validator", id, "Value"); }
    else if (c == "UnitInWeaponRange") { d.c = VDef::INRANGE; d.u = loc("validator", id, "WhichUnit", "Caster"); d.w = loc("validator", id, "OtherUnit", "Target"); d.find = s("Find", "1") != "0"; }
    else if (c == "UnitWeaponFiring" || c == "UnitWeaponAnimating") { d.c = VDef::FIRING; d.a = s("Weapon"); d.find = s("Find", "1") != "0"; }
    else if (c == "UnitCompareOrderTargetRange") { d.c = VDef::ORDERRANGE; d.a = s("AbilLink"); }
    else if (c == "UnitCompareDamageTakenTime") d.c = VDef::HURT;
    else if (c == "UnitCompareField") { d.c = VDef::FIELD; d.a = s("Field"); d.b = s("Value"); }
    else if (c == "UnitTestWeaponType") { d.c = VDef::WEAPONTYPE; d.a = s("WeaponType", "MeleeOrRanged"); d.find = s("Find", "1") != "0"; }
    else if (c == "LocationEnumArea") { d.c = VDef::AREA; d.u = loc("validator", id, "WhichLocation", "TargetPoint"); d.f = filter(s("SearchFilters")); d.x = h.cat.list("validator", id, "AreaArray"); d.v = num("validator", id, "Count"); d.op = s("Compare", "GT"); }
    else if (c == "UnitCompareCooldown") { d.c = VDef::COOLDOWN; d.a = s("CooldownLink"); }
    else if (c == "UnitCompareSpeed") d.c = VDef::SPEED;
    else if (c == "UnitDetected") d.c = VDef::DETECTED;
    else if (c == "Condition") { d.c = VDef::IF; d.x = h.cat.list("validator", id, "IfArray"); d.a = s("Else"); }
    else if (c == "LocationCreep") { d.c = VDef::ALWAYS; d.neg = s("Find", "1") != "0"; }        // no creep in the arenas
    else if (c == "LocationVision" || c == "UnitPathable" || c == "LocationPathable" || c == "LocationPlacement" || c == "LocationCompareCliffLevel" || c == "UnitScanning") {}      // flat, open ground that everybody sees
    else missing["condition C" + e->cls.substr(1) + (ask == "ids" ? " " + id : "")]++;
    return d;
}
bool Battle::doing(int u, const std::string &abil, int cmd, bool queued, int target) {
    US &s = st(u);
    int32_t id = 0;
    auto same = [&](const std::string &a) { return a == abil; };
    for (size_t i = 0; i < s.q.size(); i++) {
        if (!queued && i) break;
        auto &o = s.q[i].o;
        if (same(o.abil) && (cmd < 0 || o.cmd == cmd) && (target <= 0 || o.unit == target || (s.q[i].kind == A_ATTACK && s.target == target))) return true;
    }
    if (abil == "attack" && cmd <= 0 && s.target > 0 && (s.q.empty() || s.q[0].kind != A_MOVE) && (target <= 0 || s.target == target)) return true;
    if (s.channels > 0 || s.heal.target) { id = h.vm.str(abil); if ((s.channels > 0 && s.channelOf == id) || (s.heal.target && s.heal.abil == id)) return true; }
    return false;
}
bool Battle::check(const VDef &d, const Node &n) {
    bool r = true;
    int u = 0;
    if (d.c != VDef::ALWAYS && d.c != VDef::COMBINE && d.c != VDef::RANGE && d.c != VDef::REQUIRE && d.c != VDef::AREA && d.c != VDef::IF) {
        u = where(n, d.u).unit;
        if (u <= 0 || u >= (int)h.units.size()) return false;
    }
    switch (d.c) {
    case VDef::ALWAYS: break;
    case VDef::COMBINE: r = !d.any || d.list.empty(); for (auto v : d.list) { bool q = check(*v, n); if (d.any) { if (q) { r = true; break; } } else if (!q) { r = false; break; } } break;
    case VDef::COUNT: {
        double k = 0;
        if (d.mine) { auto i = st(u).own.find({d.beh, n.caster}); k = i != st(u).own.end() && i->second > t() + EPS; if (!k) { auto &m = st(u).b; auto j = m.find(d.beh); if (j != m.end() && !j->second.def->perCaster && j->second.from && j->second.from->caster == n.caster) k = j->second.count; } }
        else { auto i = h.units[u].beh.find(d.beh); if (i != h.units[u].beh.end()) k = i->second; }
        r = compare(d.op, k, d.v);
        break;
    }
    case VDef::TYPE: r = (h.vm.cstr(h.units[u].type) == d.a) == d.find; break;
    case VDef::FILTERS: r = passes(d.f, u, n.caster, n.player); break;
    case VDef::VITAL: {
        int at = d.a == "Energy" ? 4 : d.a == "Shields" ? 8 : 0;
        double cur = fl(h.units[u].prop[at]), top = fl(h.units[u].prop[at + 2]);
        r = compare(d.op, d.b == "Percent" || d.b == "Fraction" ? (top ? cur / top : 0) : d.b == "Deficit" ? top - cur : d.b == "Max" ? top : cur, d.v);
        break;
    }
    case VDef::RANGE: {
        Where a = where(n, d.u), b = where(n, d.w);
        double k = len(a.p.x - b.p.x, a.p.y - b.p.y);
        if (a.unit > 0) k -= st(a.unit).def->radius;
        if (b.unit > 0) k -= st(b.unit).def->radius;
        r = compare(d.op, std::max(0.0, k), d.v);
        break;
    }
    case VDef::REQUIRE: { int was = reqUnit; reqUnit = n.caster; r = met(n.player, d.a) == d.find; reqUnit = was; break; }
    case VDef::MOVER: r = (str("unit", st(u).def->id, "Mover", "Ground") == d.a) == d.find; break;
    case VDef::STATE: r = st(u).m.has(d.a.c_str()) == (d.v != 0); break;
    case VDef::MARKER: {
        if (d.a.empty() && !askAbil && n.once) {                   // has this very shot struck it already
            int k = 0;
            for (auto &m : st(u).marks) k += m.cast == n.cast;
            r = compare(d.op, k, d.v);
            break;
        }
        std::string l = !d.a.empty() ? d.a : askAbil ? askAbil->marker : askEff ? str("effect", *askEff, "Marker", ("Effect/" + *askEff).c_str()) : "";
        int32_t id = h.vm.str(l);
        int k = 0;
        for (auto &m : st(u).marks) k += m.link == id && m.by != n.caster && m.until > t();
        r = compare(d.op, k, d.v);
        break;
    }
    case VDef::QUEUE: { int tu = d.w.who == 4 ? 0 : where(n, d.w).unit; r = doing(u, d.a, d.b.empty() ? -1 : atoi(d.b.c_str()), d.queued, tu) == d.find; break; }
    case VDef::ORDERS: r = compare(d.op, d.a.empty() ? (int)st(u).q.size() : doing(u, d.a, -1, true, 0), d.v); break;
    case VDef::INRANGE: { int v = where(n, d.w).unit; bool in = false; if (v > 0) { double k = gap(u, v); if (canHit(u, v) >= 0) { int w = pick(u, v, k); in = w >= 0 && k <= arms(u)[w].reach + .05; } else if (allied(h.units[u].owner, h.units[v].owner)) for (auto &a : arms(u)) in |= k <= a.reach + .05; } r = in == d.find; break; }
    case VDef::FIRING: { US &s = st(u); bool on = (s.swing > 0 || s.beams > 0 || t() - s.fired < .1) && (d.a.empty() || s.swingWith == d.a); r = on == d.find; break; }
    case VDef::ORDERRANGE: { US &s = st(u); int v = s.target > 0 ? s.target : !s.q.empty() ? s.q[0].o.unit : 0; if (v <= 0) v = where(n, d.w).unit; if (v <= 0 || v == u) return false; r = compare(d.op, gap(u, v), d.v); break; }
    case VDef::HURT: r = compare(d.op, t() - st(u).hurt, d.v); break;
    case VDef::FIELD: {
        std::string f = d.a == "PlaneArray[0]" ? "PlaneArray[Ground]" : d.a == "PlaneArray[1]" ? "PlaneArray[Air]" : d.a, v = str("unit", st(u).def->id, f, "0");
        char *end = nullptr;
        double want = strtod(d.b.c_str(), &end);
        r = end && *end == 0 && !d.b.empty() ? compare(d.op, atof(v.c_str()), want) : (v == d.b) == (d.op != "NE");
        break;
    }
    case VDef::WEAPONTYPE: { bool hit = false; for (auto &a : arms(u)) hit |= d.a == "MeleeOrRanged" || (d.a == "Melee") == a.d->melee; r = hit == d.find; break; }
    case VDef::AREA: {
        Where w = where(n, d.u);
        int total = 0;
        for (auto x : d.x) {
            int k = 0;
            std::string vn = attrStr(x, "Validator");
            const VDef *more = vn.empty() ? nullptr : &vdef(vn);
            for (auto &q : around(w.p.x, w.p.y, attrNum(x, "Radius"))) {
                if (!passes(d.f, q.second, n.caster, n.player)) continue;
                if (more) { Node z = n; z.target = q.second; place(z.t, q.second); if (!check(*more, z)) continue; }
                k++;
            }
            total += k;
            std::string op = attrStr(x, "Compare");
            if (!op.empty() && !compare(op, k, attrNum(x, "Count"))) return d.neg;
        }
        r = compare(d.op, total, d.v);
        break;
    }
    case VDef::COOLDOWN: { auto &m = st(u).cd; auto i = m.find(d.a); r = compare(d.op, i == m.end() ? 0 : std::max(0.0, i->second - t()), d.v); break; }
    case VDef::SPEED: r = compare(d.op, t() - st(u).moving < .1 ? speedOf(u) : 0, d.v); break;
    case VDef::DETECTED: r = seen(u, n.player) && (maskOf(u) & (bCloak | bBury)); break;
    case VDef::IF: {
        bool hit = false;
        for (auto x : d.x) { std::string a = attrStr(x, "Test"), b = attrStr(x, "Return"); if (check(vdef(a), n)) { hit = true; r = b.empty() || check(vdef(b), n); break; } }
        if (!hit && !d.a.empty()) r = check(vdef(d.a), n);
        break;
    }
    }
    return d.neg ? !r : r;
}
bool Battle::valid(const std::string &eff, const Node &n) {         // would this effect take place here
    auto &l = conds("effect", eff, "ValidatorArray");
    if (l.empty()) return true;
    auto was = askEff;
    askEff = &eff;
    bool r = all(l, n);
    if (!r && eff == ask) for (auto v : l) if (!check(*v, n)) { missing["stopped " + eff + " by " + v->id]++; break; }
    askEff = was;
    return r;
}
void Battle::mark(int v, int32_t link, int by, double until) {
    auto &l = st(v).marks;
    for (size_t i = 0; i < l.size(); i++) {
        if (l[i].link == link && l[i].by == by) { l[i].until = std::max(l[i].until, until); return; }
        if (l[i].until < t() - 1) { l[i] = l.back(); l.pop_back(); i--; }
    }
    l.push_back({link, by, until});
}

// ---------------------------------------------------------------- effects
std::vector<std::pair<double, int>> Battle::around(double x, double y, double r) {
    std::vector<std::pair<double, int>> o;
    int x0 = std::max(0, (int)((x - r - 3) / CELL)), x1 = std::min(GW - 1, (int)((x + r + 3) / CELL)), y0 = std::max(0, (int)((y - r - 3) / CELL)), y1 = std::min(GH - 1, (int)((y + r + 3) / CELL));
    for (int j = y0; j <= y1; j++) for (int i = x0; i <= x1; i++) for (int u : grid[j * GW + i]) {
        if (!there(u)) continue;
        double d = len(fl(h.units[u].x) - x, fl(h.units[u].y) - y) - st(u).def->radius;
        if (d <= r) o.push_back({std::max(0.0, d), u});
    }
    std::sort(o.begin(), o.end());
    return o;
}
void Battle::sorted(const std::vector<std::string> &sorts, std::vector<std::pair<double, int>> &l, const Node &n) {
    if (sorts.empty() || l.size() < 2) return;
    std::vector<std::pair<std::vector<double>, size_t>> k(l.size());
    for (size_t i = 0; i < l.size(); i++) {
        int u = l[i].second;
        k[i].second = i;
        for (auto &s : sorts) {
            auto e = h.cat.find("targetsort", s);
            if (!e) continue;
            const std::string &c = e->cls;
            double v = 0;
            bool down = flag("targetsort", s, "Descending");
            if (c == "CTargetSortDistance") v = l[i].first;
            else if (c == "CTargetSortVitalFraction" || c == "CTargetSortVital") {
                std::string w = str("targetsort", s, "Vital", "Life");
                int at = w == "Energy" ? 4 : w == "Shields" ? 8 : 0;
                double top = fl(h.units[u].prop[at + 2]);
                v = fl(h.units[u].prop[at]);
                if (c == "CTargetSortVitalFraction") v = top > 0 ? v / top : 1;
            }
            else if (c == "CTargetSortAlliance") v = h.units[u].owner == n.player ? 0 : allied(h.units[u].owner, n.player) ? 1 : 2;
            else if (c == "CTargetSortBehaviorCount") { auto &m = h.units[u].beh; auto b = m.find(h.vm.str(str("targetsort", s, "Behavior"))); v = b == m.end() ? 0 : b->second; }
            else if (c == "CTargetSortRandom") v = rnd();
            else if (c == "CTargetSortPriority") { v = -st(u).def->priority; }
            else if (c == "CTargetSortField") v = str("unit", st(u).def->id, str("targetsort", s, "Field")) == str("targetsort", s, "Value") ? 0 : 1;
            else if (c == "CTargetSortValidator") { Node z = n; z.target = u; place(z.t, u); v = check(vdef(str("targetsort", s, "Validator")), z) ? 0 : 1; }
            else if (c == "CTargetSortMarker") v = (double)st(u).marks.size();
            else if (c == "CTargetSortAngle") v = 0;
            else missing["order " + c]++;
            k[i].first.push_back(down ? -v : v);
        }
    }
    std::stable_sort(k.begin(), k.end());
    std::vector<std::pair<double, int>> o;
    for (auto &q : k) o.push_back(l[q.second]);
    l.swap(o);
}
void Battle::runOn(const std::string &eff, const NodeP &from, int u) {
    Node n = here(from, u);
    run(eff, n);
}
void Battle::cut(int u, int hold) {
    for (auto &p : persists) if (!p.done && p.hold == hold && p.n->caster == u) p.cancelled = true;
    US &s = st(u);
    if (hold == 1) s.beams = 0; else { s.channels = 0; s.channelOf = 0; }
}
void Battle::run(const std::string &id, const Node &from) {
    if (id.empty() || depth > 24) return;
    auto e = h.cat.find("effect", id);
    if (!e) return;
    auto asking = askAbil;
    askAbil = nullptr;
    bool ok = valid(id, from);
    askAbil = asking;
    if (!ok) return;
    double chance = num("effect", id, "Chance", 1);
    if (chance < 1 && rnd() > chance) return;
    auto np = std::make_shared<Node>(from);
    np->eff = id;
    np->up = std::make_shared<Node>(from);
    np->up->up = from.up;
    np->up->eff.clear();                                         // whoever asks for the target of an effect above means its own, not what it handed down
    if (flag("effect", id, "Marker.MatchFlags[Id]")) { np->cast = ++shotNo; np->once = true; }
    const Node &n = *np;
    effects++;
    if (onEffect) onEffect(id, n, false);
    struct Over { Battle &b; const std::string &id; NodeP n; ~Over() { b.depth--; if (b.onEffect) b.onEffect(id, *n, true); } } over{*this, id, np};
    depth++;
    const std::string &c = e->cls;
    auto next = [&] { Node k = n; k.up = np; return k; };
    if (c == "CEffectSet") {
        Node k = next();
        if (str("effect", id, "TargetLocationType") == "Point") k.target = 0;
        auto &l = names("effect", id, "EffectArray");
        dry = false;
        for (auto &x : l) { run(x, k); if (dry) { dry = false; break; } }
    }
    else if (c == "CEffectDamage") damage(id, n);
    else if (c == "CEffectApplyBehavior") {
        Where w = whereOf(n, "effect", id, "WhichUnit", "Target");
        double life = flag("effect", id, "Flags[UseDuration]") || !str("effect", id, "Duration").empty() ? num("effect", id, "Duration") : 0;
        if (there(w.unit)) { auto f = std::make_shared<Node>(n); f->up = np; f->weapon = false; f->abil = 0; addBehavior(w.unit, h.vm.str(str("effect", id, "Behavior")), std::max(1, (int)num("effect", id, "Count", 1)), f, life); }
    }
    else if (c == "CEffectRemoveBehavior") {
        Where w = whereOf(n, "effect", id, "WhichUnit", "Target");
        int k = (int)num("effect", id, "Count");
        const std::string &b = str("effect", id, "BehaviorLink");
        if (w.unit > 0 && !b.empty()) dropBehavior(w.unit, h.vm.str(b), k > 0 ? k : -1, false);
    }
    else if (c == "CEffectTransferBehavior") {
        Where a = whereOf(n, "effect", id, "LaunchUnit", "Target"), b = whereOf(n, "effect", id, "ImpactUnit", "Target");
        int32_t be = h.vm.str(str("effect", id, "Behavior"));
        if (a.unit > 0 && there(b.unit)) {
            auto &m = st(a.unit).b;
            auto i = m.find(be);
            if (i != m.end()) { NodeP f = i->second.from; int k = i->second.count; double left = i->second.until > 1e17 ? 0 : i->second.until - t(); if (!flag("effect", id, "Copy")) dropBehavior(a.unit, be, -1, false); addBehavior(b.unit, be, k, f, left); }
        }
    }
    else if (c == "CEffectLaunchMissile") {
        Missile m;
        Where a = whereOf(n, "effect", id, "LaunchLocation", "SourceUnit"), b = whereOf(n, "effect", id, "ImpactLocation", "TargetUnit");
        m.n = np; m.eff = id; m.p = a.p; m.target = b.unit; m.to = b.p;
        np->weapon = false;
        m.ammo = str("effect", id, "AmmoUnit");
        m.h = a.unit > 0 ? st(a.unit).def->height + .6 : .6;
        std::string mover;
        double d = len(a.p.x - b.p.x, a.p.y - b.p.y);
        for (auto x : list("effect", id, "Movers")) { auto r = x->get("IfRangeLTE"); auto l = x->get("Link"); if (l && (mover.empty() || (r && d <= atof(r->c_str())))) mover = *l; }
        if (mover.empty()) mover = str("unit", m.ammo, "Mover");
        m.way = &mdef(mover);
        { const Phase &f = (*m.way)[0]; m.speed = f.start >= 0 ? f.start : f.gain > 0 && f.gain < 1000 ? 0 : f.top; m.out = f.out0 + rnd() * (f.out1 - f.out0); }
        double takes = 0;
        for (Missile z = m; takes < 10 && fly(z, .0625, 0) > .05; ) takes += .0625;
        if (b.unit > 0) mark(b.unit, h.vm.str(str("effect", id, "Marker", ("Effect/" + id).c_str())), n.caster, t() + takes + .1);
        if (a.unit > 0 && there(a.unit) && !h.cat.find("unit", m.ammo) && (us[a.unit].keeper || us[a.unit].released || !str("effect", id, "LaunchLocation.Value").empty())) { m.ride = a.unit; m.h = -1; us[a.unit].busy = t() + .07; }
        if (ask == "ride") missing[std::string(m.ride ? "ride " : "fly ") + id + (m.ride ? " " + st(m.ride).def->id + (us[m.ride].keeper ? " kept" : "") + (us[m.ride].released ? " released" : "") : "")]++;
        std::string l = str("effect", id, "LaunchEffect");
        missiles.push_back(m);
        launched++;
        if (!l.empty()) run(l, next());
    }
    else if (c == "CEffectEnumArea") {
        Where w = whereOf(n, "effect", id, "ImpactLocation", "TargetUnitOrPoint"), from0 = whereOf(n, "effect", id, "LaunchLocation", "SourceUnit");
        Filter f = filter(str("effect", id, "SearchFilters"));
        std::set<int> skip, done;
        for (auto x : list("effect", id, "ExcludeArray")) { auto v = x->get("Value"), q = x->get("Effect"); skip.insert(where(n, locOf(v ? *v : "Target", q ? *q : "")).unit); }
        double extra = flag("effect", id, "SearchFlags[ExtendByUnitRadius]") && w.unit > 0 ? st(w.unit).def->radius : 0, dx = w.p.x - from0.p.x, dy = w.p.y - from0.p.y, dl = len(dx, dy);
        if (dl > .01) { dx /= dl; dy /= dl; } else { double a = from0.unit > 0 ? fl(h.units[from0.unit].face) / 57.29578 : 0; dx = cos(a); dy = sin(a); }
        if (w.unit > 0 && w.unit == from0.unit && flag("effect", id, "SearchFlags[OffsetByUnitRadius]")) { double r = st(w.unit).def->radius; w.p.x += dx * r; w.p.y += dy * r; }      // begins at its edge
        std::set<int> always;                                      // counted whatever the filters say
        for (auto x : list("effect", id, "IncludeArray")) { auto v = x->get("Value"), q = x->get("Effect"); int one = where(n, locOf(v ? *v : "Target", q ? *q : "")).unit; if (one > 0) always.insert(one); }
        int most = (int)std::min(1e6, num("effect", id, "MaxCount", 1e6)), least = (int)num("effect", id, "MinCount");
        if (most <= 0) most = 1 << 20;
        std::vector<std::string> sorts;
        for (auto x : list("effect", id, "TargetSorts")) for (auto &k : x->kids) if (k.name == "SortArray") sorts.push_back(val(&k));
        std::vector<std::pair<std::string, int>> todo;
        for (auto x : list("effect", id, "AreaArray")) {
            double r = attrNum(x, "Radius", 0) + attrNum(x, "RadiusBonus", 0), rw = attrNum(x, "RectangleWidth", 0) / 2, rh = attrNum(x, "RectangleHeight", 0) / 2, arc = attrNum(x, "Arc", 360);
            bool box = r <= 0 && rw > 0;
            if (box) r = len(rw, rh);
            r += extra;
            std::string eff = attrStr(x, "Effect"), vn = attrStr(x, "Validator");
            const VDef *more = vn.empty() ? nullptr : &vdef(vn);
            int cap = (int)attrNum(x, "MaxCount", 0), k = 0;
            auto near = around(w.p.x, w.p.y, r);
            near.erase(std::remove_if(near.begin(), near.end(), [&](const std::pair<double, int> &q) {
                if (done.count(q.second) || !there(q.second) || (!always.count(q.second) && (skip.count(q.second) || !passes(f, q.second, n.caster, n.player)))) return true;
                double ex = fl(h.units[q.second].x) - w.p.x, ey = fl(h.units[q.second].y) - w.p.y, rad = st(q.second).def->radius;
                if (box && (fabs(ex * dx + ey * dy) > rh + rad || fabs(ex * -dy + ey * dx) > rw + rad)) return true;
                if (arc < 360) { double l = len(ex, ey); if (l > rad && (acos(std::max(-1.0, std::min(1.0, (ex * dx + ey * dy) / l))) - asin(std::min(1.0, rad / l))) * 57.29578 > arc / 2) return true; }
                if (more) { Node z = n; z.target = q.second; place(z.t, q.second); if (!check(*more, z)) return true; }
                return false;
            }), near.end());
            sorted(sorts, near, n);
            for (auto &q : near) {
                if ((int)done.size() >= most || (cap > 0 && k >= cap)) break;
                done.insert(q.second); k++;
                todo.push_back({eff, q.second});
            }
        }
        if ((int)done.size() >= least) for (auto &q : todo) if (there(q.second)) { Node z = next(); z.target = q.second; place(z.t, q.second); run(q.first, z); }
    }
    else if (c == "CEffectCreatePersistent") {
        Persist p;
        Where w = whereOf(n, "effect", id, "WhichLocation", "TargetPoint");
        p.n = std::make_shared<Node>(n);
        p.n->up = np; p.n->target = w.unit; p.n->t = w.p;
        p.eff = id;
        for (auto x : list("effect", id, "PeriodicEffectArray")) p.effs.push_back(val(x));
        for (auto x : list("effect", id, "PeriodicPeriodArray")) p.periods.push_back(atof(val(x).c_str()));
        for (auto x : list("effect", id, "PeriodicOffsetArray")) { auto v = split(val(x), ','); p.off.push_back({v.size() > 0 ? atof(v[0].c_str()) : 0, v.size() > 1 ? atof(v[1].c_str()) : 0}); }
        p.count = (int)num("effect", id, "PeriodCount", 0, n.player);
        p.valid = conds("effect", id, "PeriodicValidator");
        Where a = whereOf(n, "effect", id, "OffsetVectorStartLocation", "SourceUnit"), b = whereOf(n, "effect", id, "OffsetVectorEndLocation", "TargetPoint");
        double dx = b.p.x - a.p.x, dy = b.p.y - a.p.y, d = len(dx, dy);
        p.dir = d > .01 ? P2{dx / d, dy / d} : P2{0, -1};
        double delay = num("effect", id, "InitialDelay");
        p.next = t() + delay + (p.periods.empty() ? 0 : p.periods[0]);
        double ex = num("effect", id, "ExpireDelay", 0, n.player);
        p.end = ex > 0 ? t() + delay + ex : 0;
        p.channel = flag("effect", id, "Flags[Channeled]");
        p.endless = flag("effect", id, "Flags[PersistUntilDestroyed]") && p.count <= 0;
        if (p.channel && there(n.caster)) {
            p.hold = n.weapon ? 1 : n.abil ? 2 : 0;
            US &s = st(n.caster);
            if (p.hold == 1) s.beams++;
            if (p.hold == 2) { s.channels++; s.channelOf = n.abil; }
        }
        std::string first = str("effect", id, "InitialEffect");
        Node k = *p.n;
        bool runs = p.count > 0 || p.end > 0 || p.endless;
        if (runs) persists.push_back(p);
        if (!first.empty()) run(first, k);
        if (!runs) {
            if (p.hold) { US &s = st(n.caster); int &q = p.hold == 1 ? s.beams : s.channels; if (q > 0) q--; }
            std::string l = str("effect", id, "ExpireEffect"), m = str("effect", id, "FinalEffect");
            if (!l.empty()) run(l, k);
            if (!m.empty()) run(m, k);
        }
    }
    else if (c == "CEffectDestroyPersistent") {
        Where w = whereOf(n, "effect", id, "WhichLocation", "TargetPoint");
        const std::string &what = str("effect", id, "Effect");
        double r = num("effect", id, "Radius");
        int left = std::max(1, (int)num("effect", id, "Count", 1));
        for (auto &p : persists) {
            if (p.done || p.cancelled || p.eff != what || left <= 0) continue;
            P2 q = p.n->t;
            if (there(p.n->target)) place(q, p.n->target);
            if (p.n->caster != n.caster && len(q.x - w.p.x, q.y - w.p.y) > std::max(r, .5)) continue;
            p.cancelled = true; left--;
        }
    }
    else if (c == "CEffectSwitch") {
        Node k = next();
        bool hit = false;
        for (auto x : list("effect", id, "CaseArray")) {
            std::string v = attrStr(x, "Validator");
            if (!v.empty() && !check(vdef(v), k)) continue;
            hit = true;
            run(attrStr(x, "Effect"), k);
            if (attrStr(x, "FallThrough") != "1") break;
        }
        if (!hit) run(str("effect", id, "CaseDefault"), k);
    }
    else if (c == "CEffectModifyUnit") {
        Where w = whereOf(n, "effect", id, "ImpactUnit", "Target");
        if (there(w.unit)) {
            const char *vit[3] = {"Life", "Energy", "Shields"};
            for (int v = 0; v < 3; v++) {
                std::string f = std::string("VitalArray[") + vit[v] + "]";
                Unit &x = h.units[w.unit];
                double top = fl(x.prop[v * 4 + 2]), cur = fl(x.prop[v * 4]), add = num("effect", id, f + ".Change", 0, n.player) + top * num("effect", id, f + ".ChangeFraction", 0, n.player);
                if (add) x.prop[v * 4] = fx(std::min(std::max(top, cur), std::max(v ? 0.0 : .01, cur + add)));
            }
            for (auto x : list("effect", id, "Cost")) {             // cooldowns and charges
                std::string a = attrStr(x, "Abil");
                a = a.substr(0, a.find(','));
                if (a.empty()) continue;
                const ADef &d = adef(a);
                US &s = st(w.unit);
                bool set = attrStr(x, "CooldownOperation") == "Set", timed = !attrStr(x, "CooldownTimeUse").empty();
                double v = attrNum(x, "CooldownTimeUse"), now = std::max(t(), s.cd.count(d.key) ? s.cd[d.key] : 0.0);
                if (set) s.cd[d.key] = t() + v; else if (timed) s.cd[d.key] = now + v;
                double cu = attrNum(x, "ChargeCountUse"), ct = attrNum(x, "ChargeTimeUse");
                auto ch = s.charges.find(d.chargeKey);
                if (ch != s.charges.end()) { if (cu) ch->second.first = std::max(0, std::min(std::max(1, d.chargeMax), ch->second.first - (int)cu)); if (ct) ch->second.second += ct; }
            }
            std::string aim;
            for (auto x : list("effect", id, "ModifyTurret")) { auto a = attrStr(x, "AimCompleteEffect"); if (!a.empty()) aim = a; }
            if (!aim.empty()) run(aim, next());
            if (flag("effect", id, "ModifyFlags[Owner]") && there(w.unit)) { h.units[w.unit].owner = str("effect", id, "ModifyOwnerPlayer.Value", "Caster") == "Origin" ? n.player : n.player; US &s = st(w.unit); s.q.clear(); s.target = 0; s.dirty = true; }
        }
    }
    else if (c == "CEffectCreateUnit") {
        Where w = whereOf(n, "effect", id, "WhichLocation", "TargetUnit");
        std::string own = str("effect", id, "SpawnOwner.Value", "Caster"), ef = str("effect", id, "SpawnEffect");
        int owner = own == "Target" && n.target > 0 ? h.units[n.target].owner : own == "Neutral" ? 0 : own == "Source" && n.source > 0 ? h.units[n.source].owner : n.player;
        double range = num("effect", id, "SpawnRange", 500);
        int count = std::min(60, std::max(1, (int)num("effect", id, "SpawnCount", 1, n.player)));
        bool set = flag("effect", id, "CreateFlags[Placement]") && !flag("effect", id, "CreateFlags[PlacementIgnoreBlockers]"), pre = flag("effect", id, "CreateFlags[Precursor]");
        std::vector<P2> offs;
        for (auto x : list("effect", id, "SpawnOffset")) { auto v = split(val(x), ','); offs.push_back({v.size() > 0 ? atof(v[0].c_str()) : 0, v.size() > 1 ? atof(v[1].c_str()) : 0}); }
        auto l = names("effect", id, "SpawnUnit");
        if (l.empty()) { int like = whereOf(n, "effect", id, "TypeFallbackUnit", "Caster").unit; if (like > 0) l.push_back(st(like).def->id); }      // a copy of somebody
        double turned = n.source > 0 ? fl(h.units[n.source].face) / 57.29578 : 0, edge = w.unit > 0 && flag("effect", id, "CreateFlags[OffsetByRadius]") ? st(w.unit).def->radius : 0;
        if (!offs.empty()) {                                        // offsets are seen from the place towards where it comes from
            Where o = whereOf(n, "effect", id, "Origin", "SourceUnitOrPoint");
            if (len(o.p.x - w.p.x, o.p.y - w.p.y) > .05) turned = atan2(o.p.y - w.p.y, o.p.x - w.p.x);
        }
        for (auto &ty : l) {
            if (!h.cat.find("unit", ty)) continue;
            for (int i = 0; i < count; i++) {
                double a = rnd() * 6.283, r = range > 0 && offs.empty() && flag("effect", id, "CreateFlags[Placement]") ? std::min(range, .5) * rnd() : 0;
                P2 o = offs.empty() ? P2{cos(a) * r, sin(a) * r} : offs[i % offs.size()];
                if (!offs.empty()) {
                    double far = len(o.x, o.y);
                    if (far > .01) { o.x *= (far + edge) / far; o.y *= (far + edge) / far; }
                    o = {-cos(turned) * o.y - sin(turned) * o.x, -sin(turned) * o.y + cos(turned) * o.x};
                }
                int u = h.makeUnit(ty, owner, fx(w.p.x + o.x), fx(w.p.y + o.y), n.source > 0 ? h.units[n.source].face : 0);
                if (set) place(u);
                live.push_back(u);
                if (pre) { h.units[u].stand = true; if (!ef.empty() && there(u)) { Node k = next(); k.target = u; place(k.t, u); run(ef, k); } continue; }      // made only to be aimed at, as by a knockback
                h.lastUnit = u;
                Ctx q; q.player = owner; q.unit = n.caster; q.unit2 = u;
                h.fire(E_CREATED, q, [&](const Reg &r) { return (!r.unit || r.unit == n.caster) && (h.vm.cstr(r.s).empty() || (n.abil && r.s == n.abil)); });
                if (!ef.empty() && there(u)) { Node k = next(); k.target = u; place(k.t, u); run(ef, k); }
            }
        }
    }
    else if (c == "CEffectIssueOrder") {
        Where w = whereOf(n, "effect", id, "WhichUnit", "Target"), q = whereOf(n, "effect", id, "Target", "Unknown");
        if (there(w.unit)) {
            Ord o;
            o.abil = str("effect", id, "Abil"); o.cmd = (int)num("effect", id, "AbilCmdIndex");
            o.kind = loc("effect", id, "Target", "Unknown").who == 4 ? 0 : q.unit > 0 ? 2 : 1;
            o.unit = q.unit; o.x = fx(q.p.x); o.y = fx(q.p.y);
            order(w.unit, o, flag("effect", id, "CmdFlags[Queued]") ? 1 : 0);
        }
    }
    else if (c == "CEffectCancelOrder") {
        Where w = whereOf(n, "effect", id, "WhichUnit", "Target");
        if (there(w.unit)) { US &s = st(w.unit); s.castAt = 0; s.swing = 0; if (!s.q.empty()) s.q.erase(s.q.begin()); cut(w.unit, 2); }
    }
    else if (c == "CEffectTeleport") {
        Where w = whereOf(n, "effect", id, "WhichUnit", "Target"), q = whereOf(n, "effect", id, "TargetLocation", "TargetPoint");
        if (there(w.unit)) {
            if (q.unit == w.unit) q = whereOf(n, "effect", id, "PlacementAround", "TargetPoint");
            h.units[w.unit].x = fx(q.p.x); h.units[w.unit].y = fx(q.p.y);
            if (num("effect", id, "PlacementRange", 500) > 0) place(w.unit);
            if (str("effect", id, "ClearQueuedOrders") == "1") { US &s = st(w.unit); s.target = 0; s.look = 0; }
        }
    }
    else if (c == "CEffectApplyForce") {
        Where w = whereOf(n, "effect", id, "WhichUnit", "Target"), q = whereOf(n, "effect", id, "WhichLocation", "SourceUnitOrPoint");
        double a = num("effect", id, "Amount", 1), dx, dy, d;
        if (there(w.unit) && st(w.unit).def->speed > 0) { P2 p; place(p, w.unit); dx = p.x - q.p.x; dy = p.y - q.p.y; d = len(dx, dy); if (d > .01) { h.units[w.unit].x += fx(dx / d * a); h.units[w.unit].y += fx(dy / d * a); } }
    }
    else if (c == "CEffectCreateHealer") {
        Where w = whereOf(n, "effect", id, "ImpactUnit", "Target");
        std::string vit = str("effect", id, "RechargeVital", "Life");
        double rate = num("effect", id, "RechargeVitalRate", 0, n.player);
        int at = vit == "Energy" ? 4 : vit == "Shields" ? 8 : 0;
        if (there(w.unit)) {
            if (str("effect", id, "Flags[Channeled]") == "0") {
                Unit &x = h.units[w.unit];
                x.prop[at] = std::min(std::max(x.prop[at + 2], x.prop[at]), x.prop[at] + fx(rate * num("effect", id, "PeriodicPeriod", .25) * std::max(1.0, num("effect", id, "PeriodCount", 1))));
            }
            else if (there(n.caster)) {
                US &s = st(n.caster);
                s.heal.target = w.unit; s.heal.eff = id; s.heal.abil = n.abil; s.heal.vital = at; s.heal.rate = rate;
                s.heal.cost = num("effect", id, "DrainVitalCostFactor", 0); s.heal.range = n.abil ? adef(h.vm.cstr(n.abil)).range : 4;
            }
        }
    }
    else if (c == "CEffectUseMagazine") {                           // one of those inside goes to work
        dry = true;
        int u = n.caster;
        Where to = whereOf(n, "effect", id, "TargetLocation", "TargetUnit");
        if (there(u)) for (size_t k = 0; k < us[u].makes.size() && dry; k++) for (int v : us[u].makes[k].units) {
            if (h.units[v].in != u || !h.units[v].alive) continue;
            dry = false;
            h.units[v].in = 0;
            h.units[v].x = h.units[u].x; h.units[v].y = h.units[u].y; h.units[v].face = h.units[u].face;
            us[v].target = to.unit; us[v].look = t() + 1;
            live.push_back(v);
            Node z = next(); z.target = v; place(z.t, v);
            run(str("effect", id, "AmmoEffect"), z);
            break;
        }
    }
    else if (c == "CEffectEnumMagazine") {
        int u = whereOf(n, "effect", id, "WhichUnit", "Target").unit;
        std::string out = str("effect", id, "EffectExternal"), in = str("effect", id, "EffectInternal");
        if (there(u)) {
            std::vector<int> l;
            for (auto &m : us[u].makes) l.insert(l.end(), m.units.begin(), m.units.end());
            for (int v : l) {
                if (!h.units[v].alive) continue;
                bool inside = h.units[v].in != 0;
                Node z = next(); z.target = v; place(z.t, v);
                if (!inside && n.target > 0 && n.target != u && canHit(v, n.target) >= 0) { us[v].target = n.target; us[v].look = t() + 1; }
                run(inside ? in : out, z);
            }
        }
    }
    else if (c == "CEffectReleaseMagazine") {                       // from now on it is on its own
        int v = there(n.source) && us[n.source].keeper ? n.source : there(n.target) && us[n.target].keeper ? n.target : 0;
        if (v) {
            int u = us[v].keeper;
            std::string last;
            for (auto &m : us[u].makes) if (std::find(m.units.begin(), m.units.end(), v) != m.units.end()) last = m.d->release;
            us[v].keeper = 0; us[v].external = false; us[v].released = true;
            if (!last.empty() && there(u)) { Node z = next(); z.caster = z.source = u; place(z.c, u); z.s = z.c; z.target = v; place(z.t, v); run(last, z); }
        }
    }
    else if (c == "CEffectUserData") {}                              // the timing of beams: their behaviour on the target carries it here
    else missing["effect " + c + (ask == "ids" ? " " + id : "")]++;
}

// ---------------------------------------------------------------- damage
const MDef &Battle::mdef(const std::string &mover) {
    auto i = mdefs.find(mover);
    if (i != mdefs.end()) return i->second;
    MDef d;
    for (auto x : mover.empty() ? std::vector<const Xml *>() : h.cat.list("mover", mover, "MotionPhases")) {
        Phase p;
        auto of = [&](const char *k) -> std::string { for (auto &q : x->kids) if (q.name == k) return val(&q); auto a = x->get(k); return a ? *a : ""; };
        auto real = [&](const char *k, double z) { std::string s = of(k); return s.empty() ? z : atof(s.c_str()); };
        std::string by = of("Driver");
        p.how = by == "Throw" ? Phase::THROWN : by == "Ballistic" ? Phase::BALLISTIC : Phase::GUIDED;
        p.start = real("Speed", -1); p.gain = real("Acceleration", -1); p.top = real("MaxSpeed", -1); p.time = real("FlightTime", 0);
        auto o = split(of("Outro"), ',');
        if (!o.empty()) { p.out0 = atof(o[0].c_str()); p.out1 = o.size() > 1 ? atof(o[1].c_str()) : p.out0; }
        auto v = split(of("ThrowVector"), ',');
        if (p.how == Phase::THROWN && v.size() == 3) { double a = atof(v[0].c_str()), b = atof(v[1].c_str()), c = atof(v[2].c_str()), l = sqrt(a * a + b * b + c * c); p.ahead = l > 0 ? std::max(0.0, -b / l) : 1; }
        if (p.top < 0 && d.empty()) p.top = p.start > 0 ? p.start : 18.75;
        if (p.top > 400) p.top = 400;
        d.push_back(p);
    }
    if (d.empty()) { Phase p; p.top = 18.75; d.push_back(p); }
    return mdefs[mover] = d;
}
double Battle::fly(Missile &m, double dt, double near) {
    for (int guard = 0; guard < 8 && dt > 1e-6; guard++) {
        const Phase &f = (*m.way)[m.at];
        bool last = m.at + 1 >= (int)m.way->size();
        double dx = m.to.x - m.p.x, dy = m.to.y - m.p.y, d = len(dx, dy);
        if (d <= near + .02) return 0;
        dx /= d; dy /= d;
        double go, use = dt;
        if (f.how == Phase::BALLISTIC) {
            double left = f.time > 0 ? f.time - m.since : d / std::max(1.0, f.start > 0 ? (f.start + std::max(f.start, f.top)) / 2 : f.top);
            go = left <= dt ? d : d * dt / left;
            m.speed = go / dt;
        }
        else {
            if (f.gain > 0 && f.top > 0) m.speed = m.speed < f.top ? std::min(f.top, m.speed + f.gain * dt) : std::max(f.top, m.speed - f.gain * dt);
            else if (f.top > 0) m.speed = f.top;
            go = m.speed * dt;
            if (!last && m.out != 0) {                             // where the next part begins
                double room = m.out > 0 ? m.out - m.gone : d + m.out;
                if (room <= go) { use = m.speed > 0 ? std::max(0.0, std::min(dt, room / m.speed)) : 0; go = std::max(0.0, room); }
            }
        }
        double on = std::min(d, go * f.ahead);
        m.p = {m.p.x + dx * on, m.p.y + dy * on};
        m.dir = {dx, dy};
        m.gone += go; m.since += use; m.age += use;
        dt -= use;
        if (!last && m.out != 0 && (m.out > 0 ? m.gone >= m.out - 1e-6 : d - on <= -m.out + 1e-6)) {
            const Phase &q = (*m.way)[++m.at];
            m.gone = m.since = 0; m.out = q.out0 + rnd() * (q.out1 - q.out0);
            if (q.start >= 0) m.speed = q.start;
        }
        else if (use < dt) break;
    }
    return std::max(0.0, len(m.to.x - m.p.x, m.to.y - m.p.y) - near);
}
void Battle::answer(int u, int foe, bool help) {
    auto turnOn = [&](int v) {
        US &q = st(v);
        if (q.keeper || (there(q.target) && (tune("urgent", 1) <= 0 || priority(v, q.target) >= priority(v, foe))) || q.beams || q.def->response == "Nothing" || q.def->response == "Flee" || q.m.has("Passive") || canHit(v, foe) < 0) return;
        if (!q.q.empty() && (q.q[0].kind == A_MOVE || q.q[0].kind == A_CAST || q.q[0].o.kind == 2)) return;
        q.target = foe;
        q.look = t() + .25;
    };
    if (!there(foe) || !enemies(h.units[u].owner, h.units[foe].owner) || tune("answer", 1) <= 0) return;
    turnOn(u);
    if (!help || t() < us[u].called + 2) return;                   // every two seconds, as far as 4
    us[u].called = t();
    for (auto &q : around(fl(h.units[u].x), fl(h.units[u].y), 4)) if (q.second != u && there(q.second) && h.units[q.second].owner == h.units[u].owner) turnOn(q.second);
}
void Battle::damage(const std::string &id, const Node &n) {
    Where w = whereOf(n, "effect", id, "ImpactLocation", "TargetUnitOrPoint");
    std::string kind = str("effect", id, "Kind", "Spell"), splash = str("effect", id, "KindSplash", "Splash");
    auto &areas = list("effect", id, "AreaArray");
    bool kill = flag("effect", id, "Flags[Kill]");
    double more = num("effect", id, "Random", 0), extra = bonus;
    bonus = 0;
    auto hit = [&](int u, double frac, const std::string &k) {
        Unit &x = h.units[u];
        if (n.once) st(u).marks.push_back({0, n.caster, t() + 4, n.cast});
        const UDef &d = *st(u).def;
        double a = num("effect", id, "Amount", 0, n.player) + (more > 0 ? floor(rnd() * (more + 1)) : 0) + extra;
        for (auto &q : d.attrs) a += num("effect", id, "AttributeBonus[" + q + "]", 0, n.player);
        for (int v = 0; v < 3; v += 2) {
            const char *nm = v ? "Shields" : "Life";
            a += num("effect", id, std::string("VitalFractionCurrent[") + nm + "]") * fl(x.prop[v * 4]) + num("effect", id, std::string("VitalFractionMax[") + nm + "]") * fl(x.prop[v * 4 + 2]);
        }
        if (kill) a = fl(x.prop[0] + x.prop[8]) + 100000;
        strike(u, a * frac * num("effect", id, "Fraction", 1), k, id, n, kill);
    };
    if (areas.empty()) {
        if (there(w.unit)) hit(w.unit, 1, kind);
        return;
    }
    bool self = there(w.unit) && !loc("effect", id, "ImpactLocation", "TargetUnitOrPoint").point;
    Filter f = filter(str("effect", id, "SearchFilters"));
    std::set<int> skip;
    for (auto x : list("effect", id, "ExcludeArray")) { auto v = x->get("Value"), q = x->get("Effect"); skip.insert(where(n, locOf(v ? *v : "Target", q ? *q : "")).unit); }
    if (self && w.unit != n.source) { hit(w.unit, 1, kind); skip.insert(w.unit); }      // the one that is hit takes all of it, whoever is excluded from the area around it
    double most = 0, wide = flag("effect", id, "SearchFlags[ExtendByUnitRadius]") && w.unit > 0 ? st(w.unit).def->radius : 0;
    for (auto a : areas) most = std::max(most, attrNum(a, "Radius", 0));
    double dx = w.p.x - n.s.x, dy = w.p.y - n.s.y;
    for (auto &q : around(w.p.x, w.p.y, most + wide)) {
        if (skip.count(q.second) || !there(q.second) || !passes(f, q.second, n.caster, n.player)) continue;
        double best = 0;
        for (auto a : areas) {
            if (q.first > attrNum(a, "Radius", 0) + wide) continue;
            double arc = attrNum(a, "Arc", 360);
            if (arc < 360) {
                double ex = fl(h.units[q.second].x) - n.s.x, ey = fl(h.units[q.second].y) - n.s.y, l = len(dx, dy) * len(ex, ey);
                if (l > 1e-6 && (acos(std::max(-1.0, std::min(1.0, (dx * ex + dy * ey) / l))) - asin(std::min(1.0, st(q.second).def->radius / std::max(1e-6, len(ex, ey))))) * 57.2958 > arc / 2) continue;
            }
            best = std::max(best, attrNum(a, "Fraction", 1));
        }
        if (best > 0) hit(q.second, best, splash);
    }
}
void Battle::strike(int u, double amount, const std::string &kind, const std::string &eff, const Node &n, bool sure) {
    if (!there(u)) return;
    if (h.units[u].stand) { if (sure) h.killUnit(u, 0, true); return; }      // a placeholder takes no blows; told to go, it goes
    if (st(u).dirty) recompute(u);
    Unit *x = &h.units[u];
    if (amount <= 0 || (!sure && (x->stateOn.count(8) || us[u].m.has("Invulnerable") || us[u].def->invulnerable || us[u].m.has("Stasis")))) return;
    double tried = amount;
    auto listed = [&](const std::vector<std::string> &l) { for (auto &s : l) if (s == eff) return true; return false; };
    auto answers = [&](const BDef &d, int owner, int other) {       // does this behaviour react to the blow
        if (d.kindOff.count(kind) || amount < d.minimum || (!d.effOnly.empty() && !listed(d.effOnly)) || listed(d.effNot)) return false;
        if ((d.who.req || d.who.exc) && !passes(d.who, other, owner, h.units[owner].owner)) return false;
        if (d.cool > 0) { auto i = st(owner).cd.find(d.coolKey); if (i != st(owner).cd.end() && i->second > t()) return false; }
        return d.chance >= 1 || rnd() <= d.chance;
    };
    bool by = n.caster > 0 && n.caster < (int)h.units.size();
    if (by) {
        US &c = st(n.caster);
        if (c.dirty) recompute(n.caster);
        amount *= std::max(0.0, 1 + c.m.get("DamageDealtFraction." + kind));
        amount += c.m.get("DamageDealtUnscaled." + kind) + c.m.get("DamageDealtScaled." + kind);
        double top = c.m.get("DamageDealtMaximum." + kind, 0);
        if (top > 0) amount = std::min(amount, top);
        if (!sure && !c.m.response.empty()) {
            std::vector<int32_t> resp = c.m.response;
            for (int32_t b : resp) {
                auto i = us[n.caster].b.find(b);
                if (i == us[n.caster].b.end()) continue;
                const BDef &d = *i->second.def;
                if (!d.attacker || i->second.answering || (d.fatal && amount < fl(x->prop[0] + x->prop[8])) || !answers(d, n.caster, u)) continue;
                if (d.cool > 0) us[n.caster].cd[d.coolKey] = t() + d.cool;
                amount = amount * d.modFraction + d.modAmount;
                if (!d.handled.empty()) { Node k = here(i->second.from, n.caster); k.up = std::make_shared<Node>(n); k.source = n.caster; place(k.s, n.caster); k.target = u; place(k.t, u); i->second.answering = true; run(d.handled, k); if (auto j = us[n.caster].b.find(b); j != us[n.caster].b.end()) j->second.answering = false; }
                if (!there(u)) return;
                x = &h.units[u];
            }
        }
    }
    amount *= std::max(0.0, 1 + us[u].m.get("DamageTakenFraction." + kind)) * std::max(0.0, 1 + us[u].m.get("UnifiedDamageTakenFraction." + kind));
    if (!sure) amount = std::min(amount, us[u].m.get("DamageTakenMaximum." + kind, 1e9));
    if (!us[u].m.response.empty()) {
        std::vector<int32_t> resp = us[u].m.response;
        for (int32_t b : resp) {
            auto i = us[u].b.find(b);
            if (i == us[u].b.end()) continue;
            const BDef &d = *i->second.def;
            if (d.attacker || i->second.answering || (sure && !d.fatal) || (d.fatal && amount < fl(x->prop[0] + x->prop[8])) || !answers(d, u, by ? n.caster : u)) continue;
            if (d.cool > 0) us[u].cd[d.coolKey] = t() + d.cool;
            double was = amount;
            amount = amount * d.modFraction + d.modAmount;
            if (d.clampMax > 0) amount = std::min(amount, d.clampMax);
            if (d.clampMin > 0) amount = std::max(amount, d.clampMin);
            if (d.modLimit > 0) {                                  // a pool of absorption that runs out
                double used = std::min(was - amount, d.modLimit - i->second.used);
                i->second.used += used;
                amount = was - used;
                if (i->second.used >= d.modLimit - 1e-6) dropBehavior(u, b, -1, false);
            }
            if (!d.handled.empty()) {
                NodeP f; { auto j = us[u].b.find(b); if (j != us[u].b.end()) { f = j->second.from; j->second.answering = true; } }
                Node k = here(f, u);
                k.up = std::make_shared<Node>(n); k.source = u; place(k.s, u);
                if (by) { k.target = n.caster; place(k.t, n.caster); }
                run(d.handled, k);
                if (auto j = us[u].b.find(b); j != us[u].b.end()) j->second.answering = false;
            }
            if (!there(u)) return;
            x = &h.units[u];
        }
    }
    static const char *ways[] = {"Normal", "Remove", "Blast", "Disintegrate", "Eat", "Electrocute", "Eviscerate", "Fire", "Freeze", "Impact", "Morph", "Reincarnation", "Silentkill", "Squish", "Timeout", "Unlink"};
    auto kindOf = [&] { const std::string &w = str("effect", eff, "Death", "Normal"); for (int i = 1; i < 16; i++) if (w == ways[i]) return i; return 0; };
    const bool plain = sure && num("effect", eff, "Amount") <= 0;  // ends a unit without being a blow: the game counts no damage for it
    auto tell = [&](double done, bool dies) {
        if (plain) done = tried = 0;
        Ctx c;
        c.how = dies ? kindOf() : 0;
        c.unit = u; c.unit2 = n.caster; c.player = h.units[u].owner; c.dmgPlayer = n.player; c.effect = h.vm.str(eff); c.amount = fx(done); c.attempted = fx(tried); c.death = dies;
        int kindNo = kind == "Spell" ? 0 : kind == "Melee" ? 1 : kind == "Ranged" ? 2 : kind == "Splash" ? 3 : -1;
        h.fire(E_DAMAGED, c, [&](const Reg &r) { return (!r.unit || r.unit == u) && (r.a < 0 || r.a == kindNo) && (r.b == 0 || (r.b == 1) == dies) && (!r.s || h.vm.cstr(r.s).empty() || r.s == c.effect); });
    };
    if (amount <= 0) { tell(0, false); return; }                   // scripts hear of a blow that was taken away altogether, too: barriers that stop one hit end this way
    if (us[u].dirty) recompute(u);
    double red = sure ? 0 : num("effect", eff, "ArmorReduction", 1), sh = fl(x->prop[8]), life = fl(x->prop[0]), done = 0;
    const std::string &ty = us[u].def->id;
    double left = amount;
    if (sh > 0) {
        double bonus = num("effect", eff, "ShieldBonus", 0, n.player), arm = (num("unit", ty, "ShieldArmor", 0, x->owner) + us[u].m.get("ShieldArmorBonus")) * us[u].m.get("ShieldArmorMultiplier", 1) * red;
        double q = std::max(.5, left + bonus - arm), take = std::min(sh, q);
        x->prop[8] = fx(sh - take);
        done += take;
        left = q > 0 ? left * (1 - take / q) : 0;
    }
    if (left > 1e-6) {
        double arm = (fl(x->prop[35]) + upgraded("unit", ty, "LifeArmor", x->owner) + us[u].m.get("LifeArmorBonus")) * us[u].m.get("LifeArmorMultiplier", 1) * red;
        double q = std::max(.5, left - arm);
        done += std::min(q, life);
        life -= q;
        x->prop[0] = fx(std::max(0.0, life));
    }
    if (!flag("effect", eff, "Flags[NoDamageTimerReset]")) us[u].hurt = t();
    us[u].hitBy = n.caster;
    if (by && flag("effect", eff, "ResponseFlags[Acquire]")) answer(u, n.caster, flag("effect", eff, "SearchFlags[CallForHelp]"));
    hits++;
    if (onHit) onHit(u, n.caster, eff, done, fl(h.units[u].prop[0]), fl(h.units[u].prop[8]));
    total += done;
    bool dies = life <= 0.0005;
    tell(done, dies);
    for (int v = 0; v < 3; v++) {
        double leech = num("effect", eff, std::string("LeechFraction[") + (v == 0 ? "Life" : v == 1 ? "Energy" : "Shields") + "]");
        if (leech > 0 && there(n.caster)) { Unit &q = h.units[n.caster]; q.prop[v * 4] = std::min(std::max(q.prop[v * 4 + 2], q.prop[v * 4]), q.prop[v * 4] + fx(done * leech)); }
    }
    if (dies && there(u) && h.units[u].prop[0] <= 2) {
        deaths++;
        us[u].diedAt = t();
        auto last = us[u].m.death;
        Node k = here(nullptr, u);
        k.up = std::make_shared<Node>(n);
        h.killUnit(u, flag("effect", eff, "Flags[NoKillCredit]") && !there(n.caster) ? 0 : n.caster, false, kindOf());      // replays name nobody for a NoKillCredit end whose caster is gone (a broodling outliving its escort), else the caster (a shade's adept, a suicide the unit itself)
        for (auto &e : last) if (e.second >= 1 || rnd() <= e.second) run(e.first, k);
    }
}

// ---------------------------------------------------------------- upgrades
double Battle::upgraded(const char *kind, const std::string &id, const std::string &path, int player) {
    if (player < 0 || player >= NPL || up[player].empty()) return 0;
    auto i = up[player].find(std::string(kind) + "|" + id + "|" + path);
    return i == up[player].end() ? 0 : i->second;
}
void Battle::upgrade(int player, const std::string &id, int levels) {
    if (player < 0 || player >= NPL || !levels) return;
    level[player][id] += levels;
    for (auto i = allow.begin(); i != allow.end(); ) if (i->first.first == player) i = allow.erase(i); else ++i;
    for (int u : live) if (h.units[u].owner == player) st(u).dirty = true;
    for (auto x : h.cat.list("upgrade", id, "EffectArray")) {
        auto r = x->get("Reference"), v = x->get("Value"), op = x->get("Operation");
        if (!r || !v) continue;
        size_t a = r->find(','), b = r->find(',', a + 1);
        if (a == std::string::npos || b == std::string::npos) continue;
        std::string kind = r->substr(0, a), key;
        for (auto &c : kind) c = (char)tolower((uint8_t)c);
        double n = atof(v->c_str()) * levels;
        if (op && *op == "Set") {                                  // numbers only: names and pictures are handled by the interface
            char *end = nullptr;
            double to = strtod(v->c_str(), &end);
            if (end == v->c_str() || *end) continue;
            std::string id2 = r->substr(a + 1, b - a - 1), path = r->substr(b + 1);
            up[player][kind + "|" + id2 + "|" + path] = to - num(kind.c_str(), id2, path);
            continue;
        }
        if (op && *op == "Subtract") n = -n;
        else if (op && *op != "Add" && *op != "AddBaseMultiply") { missing["upgrade operation " + *op]++; continue; }
        up[player][kind + "|" + r->substr(a + 1, b - a - 1) + "|" + r->substr(b + 1)] += n;
        if (kind == "unit" && (r->substr(b + 1) == "LifeMax" || r->substr(b + 1) == "ShieldsMax")) {
            int at = r->substr(b + 1) == "LifeMax" ? 0 : 8;
            std::string ty = r->substr(a + 1, b - a - 1);
            for (int u : live) if (h.units[u].owner == player && h.vm.cstr(h.units[u].type) == ty) { h.units[u].prop[at + 2] += fx(n); h.units[u].prop[at] += fx(n); }
        }
    }
}
