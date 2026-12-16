// Loads the map, lets it run for some game time and reports what happened.
// usage: test_run <work dir> <src dir> <game seconds> [option=value ...]
#include "battle.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

// Script names carry Chinese text as hex: E9 80 89 -> the character.
static std::string plain(const std::string &s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ) {
        auto hx = [&](size_t k) { return k + 1 < s.size() && isxdigit((uint8_t)s[k]) && isxdigit((uint8_t)s[k + 1]) ? (int)strtol(s.substr(k, 2).c_str(), nullptr, 16) : -1; };
        int a = hx(i), b = hx(i + 2), c = hx(i + 4);
        if ((s[i] == 'E' || s[i] == 'e') && a >= 0xE3 && a <= 0xE9 && b >= 0x80 && b < 0xC0 && c >= 0x80 && c < 0xC0) { o += (char)a; o += (char)b; o += (char)c; i += 6; }
        else o += s[i++];
    }
    return o;
}

int main(int argc, char **argv) {
    std::vector<int> calls;
    std::string traceAt;
    for (int i = 4; i < argc; i++) if (!strncmp(argv[i], "trace=", 6)) traceAt = argv[i] + 6;
    if (argc < 4) return 2;
    std::string w = argv[1], s = argv[2];
    Host h;
    for (int i = 4; i < argc; i++) { std::string o = argv[i]; size_t q = o.find('='); if (q != std::string::npos) h.options[o.substr(0, q)] = o.substr(q + 1); }
    auto t0 = std::chrono::steady_clock::now();
    auto ms = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); };
    std::string one, put;
    for (int i = 4; i < argc; i++) { if (!strncmp(argv[i], "rules=", 6)) one = argv[i] + 6; if (!strncmp(argv[i], "save=", 5)) put = argv[i] + 5; }
    const std::string m = w + "/sc2/mods/", c = w + "/sc2/campaigns/";
    bool ok = !one.empty() ? h.loadRules(one) : h.load({s, w + "/map", w + "/verify/Base.SC2Data", w + "/achievements/Base.SC2Data", w + "/al/Base.SC2Data", m + "core.sc2mod/base.sc2data", m + "liberty.sc2mod/base.sc2data"},
                     {m + "core.sc2mod", m + "liberty.sc2mod", m + "swarm.sc2mod", m + "void.sc2mod", w + "/voidmulti", c + "liberty.sc2campaign", c + "swarm.sc2campaign",
                      c + "void.sc2campaign", w + "/verify", w + "/assets", w + "/egg", w + "/achievements", w + "/al", w + "/map"}, w + "/map");
    printf("load %s in %.0f ms: %zu data entries, %zu strings, %zu learned weights, map %dx%d\n", ok ? "ok" : "FAILED", ms(), h.cat.size(), h.strings.size(), h.weights.size(), h.mapW, h.mapH);
    for (auto &e : h.vm.errors) printf("  %s\n", e.c_str());
    if (!ok) return 1;
    if (!put.empty()) {
        std::set<std::string> kinds;
        size_t at = put.rfind('*');
        for (size_t i = at + 1, e; i < put.size(); i = e + 1) { e = std::min(put.find(44, i), put.size()); kinds.insert(put.substr(i, e - i)); }
        printf("rules file %s\n", h.saveRules(put.substr(0, at), kinds) ? "written" : "NOT WRITTEN");
    }
    std::string count;
    for (int i = 4; i < argc; i++) if (!strncmp(argv[i], "count=", 6)) count = argv[i] + 6;
    if (!count.empty()) h.vm.entered.resize(h.vm.funcs.size());
    double a = ms();
    h.begin();
    printf("start-up %.0f ms: %zu triggers, %zu events, %zu waiting jobs\n", ms() - a, h.trigs.size() - 1, h.regs.size(), h.jobs.size());
    a = ms();
    for (int sec = 0; sec < atoi(argv[3]); sec++) {
        double b = ms();
        if (!traceAt.empty() && atoi(traceAt.c_str()) == sec) h.vm.trace = &calls;
        for (int i = 4; i < argc; i++) {                        // @second:click:control  @second:select:unit  @second:say:text
            int at, id;
            char what[16], rest[200];
            if (sscanf(argv[i], "@%d:%15[a-z]:%199[^\n]", &at, what, rest) != 3 || at != sec) continue;
            id = atoi(rest);
            if (!strcmp(what, "click")) {
                int on = 0, all = 0;
                for (auto &r : h.regs) if (r.k == E_CONTROL) { all++; on += h.trigs[r.trig].on; printf("     listens: %s player %d control %d event %d %s\n", plain(h.vm.funcs[h.trigs[r.trig].fn].name).c_str(), r.player, r.a, r.b, h.trigs[r.trig].on ? "" : "(off)"); }
                printf("     control %d visible %d, %d of %d listeners on, trace %s\n", id, h.visible(id, h.human), on, all, h.vm.trace ? "on" : "off");
            }
            printf("  >> second %d: %s %s\n", sec, what, rest);
            if (!strcmp(what, "click")) h.click(id); else if (!strcmp(what, "select")) h.selectUnit(id); else if (!strcmp(what, "key")) { h.key(id, true); h.key(id, false); } else h.chat(rest);
        }
        size_t e = h.errorCount.size(), l = h.log.size();
        h.advance(1000);
        for (int i = 4; i < argc; i++) if (!strncmp(argv[i], "probe=", 6)) {            // who stands where, and may they fight
            int from = atoi(argv[i] + 6), every = 10;
            if (const char *c = strchr(argv[i], ',')) every = atoi(c + 1);
            if (sec < from || (sec - from) % every || sec > from + every * 12) continue;
            auto &b = *h.battle;
            std::map<int, std::array<int, 5>> n;                                        // owner -> units, armed, with orders, with a target, can hit someone
            std::map<int, std::string> first;
            for (int u : b.live) {
                auto &x = h.units[u];
                auto &q = n[x.owner];
                bool armed = !b.weapons(u).empty();
                q[0]++; q[1] += armed; q[2] += !b.st(u).q.empty(); q[3] += b.st(u).target > 0;
                if (armed && first[x.owner].size() < 150) { char t[160]; std::string fl; for (auto &f : b.st(u).m.flags) fl += f + " "; snprintf(t, sizeof t, " %s(%.0f,%.0f)%s%s", h.vm.cstr(x.type).c_str(), gx::fl(x.x), gx::fl(x.y), b.st(u).q.empty() ? "" : "*", fl.empty() ? "" : ("[" + fl + "]").c_str()); first[x.owner] += t; }
            }
            printf("  probe %d s: shots %lld deaths %lld\n", sec, (long long)b.shots, (long long)b.deaths);
            for (auto &q : n) { std::string foes; for (auto &z : n) if (b.enemies(q.first, z.first)) foes += " " + std::to_string(z.first); printf("    player %2d: %3d units, %3d armed, %3d ordered, %3d targeting, enemies:%s |%s\n", q.first, q.second[0], q.second[1], q.second[2], q.second[3], foes.c_str(), first[q.first].c_str()); }
        }        if (h.vm.trace) {
            h.vm.trace = nullptr;
            printf("  -- functions entered in second %d\n", sec);
            int last = -1, rep = 0, lines = 0;
            for (int x : calls) {
                if (x == last) { rep++; continue; }
                if (rep) printf("       (repeated %d more times)\n", rep);
                rep = 0; last = x;
                std::string nm = plain(h.vm.funcs[x & 0xFFFFF].name);
                if (nm.find("Animation") != std::string::npos || nm.find("CheckInit") != std::string::npos || nm.find("TriggerRefreshDamage") != std::string::npos || nm.find("2DCritter") != std::string::npos || nm.find("GetArraySize") != std::string::npos || nm.find("ConvertArrayType") != std::string::npos) continue;
                if (lines++ < 90) printf("     %*s%s\n", (x >> 20) * 2, "", nm.c_str());
            }
        }
        if (ms() - b > 100 || h.errorCount.size() != e || h.log.size() != l) printf("  second %d: %.0f ms, jobs %zu, units %zu, controls %zu, log +%zu, errors +%zu\n", sec + 1, ms() - b, h.jobs.size(), h.units.size() - 1, h.controls.size() - 1, h.log.size() - l, h.errorCount.size() - e);
    }
    printf("%s game seconds took %.0f ms: %zu jobs, %zu units, %zu dialogs, %zu controls, %zu points\n", argv[3], ms() - a, h.jobs.size(), h.units.size() - 1, h.dialogs.size() - 1, h.controls.size() - 1, h.points.size());

    if (!count.empty()) {
        printf("\n== how often script functions ran (names containing: %s)\n", count.c_str());
        std::vector<std::pair<int64_t, std::string>> l;
        for (size_t i = 0; i < h.vm.funcs.size(); i++) {
            if (!h.vm.entered[i]) continue;
            std::string nm = h.vm.funcs[i].name + " = " + plain(h.vm.funcs[i].name);      // patterns may be given as hex
            for (size_t p = 0; p < count.size(); ) { size_t e = count.find(',', p); if (e == std::string::npos) e = count.size(); if (nm.find(count.substr(p, e - p)) != std::string::npos) { l.push_back({-h.vm.entered[i], nm}); break; } p = e + 1; }
        }
        std::sort(l.begin(), l.end());
        for (size_t i = 0; i < l.size() && i < 40; i++) printf("  %lld %s\n", (long long)-l[i].first, l[i].second.c_str());
    }
    printf("in use: %s\n", h.stats.c_str());
    int ca = 0, da = 0, cv = 0; std::map<std::string, int> shape;
    for (size_t i = 1; i < h.controls.size(); i++) if (h.controls[i].alive) { ca++; cv += h.visible((int)i, h.human); }
    for (size_t i = 1; i < h.dialogs.size(); i++) if (h.dialogs[i].alive) { da++; auto &d = h.dialogs[i]; bool gone = d.unit && !h.units[d.unit].alive; shape[std::string(d.unit ? gone ? "on a gone unit" : "on a unit" : "screen") + (d.vis ? ", shown" : ", hidden")]++; }
    printf("controls alive %d, visible %d; dialogs alive %d:", ca, cv, da);
    for (auto &s : shape) printf(" %s %d;", s.first.c_str(), s.second);
    puts("");
    auto &b = *h.battle;
    printf("\n== battle: %lld shots, %lld hits, %.0f damage, %lld deaths, %lld missiles, %lld abilities, %lld effects; %zu units alive\n", (long long)b.shots, (long long)b.hits, b.total, (long long)b.deaths, (long long)b.launched, (long long)b.casts, (long long)b.effects, b.live.size());
    printf("not simulated yet:");
    for (auto &m : b.missing) printf(" %s x%d;", m.first.c_str(), m.second);
    printf("\nplayer types: none %d user %d computer %d; by slot:", h.C("c_playerTypeNone"), h.C("c_playerTypeUser"), h.C("c_playerTypeComputer"));
    for (int i = 0; i < 16; i++) printf(" %d", h.vm.call("PlayerType", {i}));
    printf("\n");
    printf("\n== script errors: %zu kinds\n", h.errorCount.size());
    int n = 0;
    for (auto &e : h.errorCount) if (n++ < 12) printf("  %dx %.300s\n", e.second, e.first.c_str());
    printf("\n== engine functions still missing, by use\n");
    std::vector<std::pair<int64_t, std::string>> miss;
    for (size_t i = 0; i < h.vm.funcs.size(); i++) if (h.vm.funcs[i].native && h.vm.calls[i] && !h.vm.bound[i]) miss.push_back({-h.vm.calls[i], h.vm.funcs[i].name});
    std::sort(miss.begin(), miss.end());
    for (size_t i = 0; i < miss.size() && i < 45; i++) printf("  %lld %s%s", (long long)-miss[i].first, miss[i].second.c_str(), i % 4 == 3 ? "\n" : " ");
    printf("\n\n== log (%zu lines)\n", h.log.size());
    for (size_t i = 0; i < h.log.size() && i < 25; i++) printf("  %.200s\n", h.log[i].c_str());
    printf("\n== on screen for the player\n");
    n = 0;
    for (int i = 1; i < (int)h.controls.size() && n < 45; i++) {
        if (!h.visible(i, h.human)) continue;
        const std::string &t = h.text(h.prop(i, 1, h.human));
        if (t.empty()) continue;
        float r[4];
        h.rect(i, h.human, 1280, 720, r);
        printf("  #%d type %d at %.0f,%.0f size %.0fx%.0f: %.90s\n", i, h.controls[i].type, r[0], r[1], r[2], r[3], t.c_str());
        n++;
    }
    std::map<std::string, int> kinds;
    for (size_t i = 1; i < h.units.size(); i++) if (h.units[i].alive) kinds[h.text(h.units[i].type)]++;
    printf("\n== waiting jobs\n");
    n = 0;
    for (auto &j : h.jobs) if (n++ < 15) printf("  wake in %lld ms, waits for job %d, %lld ops: %.260s\n", (long long)(j.second->t.wake - h.now), j.second->waitFor, (long long)j.second->t.ops, h.vm.where(j.second->t).c_str());
    printf("\n== buttons the player can press\n");
    n = 0;
    for (int i = 1; i < (int)h.controls.size() && n < 40; i++) {
        if (!h.visible(i, h.human) || h.controls[i].type != 3 || !h.prop(i, 13, h.human)) continue;
        float r[4];
        h.rect(i, h.human, 1280, 720, r);
        printf("  #%d at %.0f,%.0f size %.0fx%.0f text '%.40s' tip '%.80s' hook '%s'\n", i, r[0], r[1], r[2], r[3], h.text(h.prop(i, 1, h.human)).c_str(), h.text(h.prop(i, 11, h.human)).c_str(), h.controls[i].hook.c_str());
        n++;
    }
    printf("\n== units of the player and their shop (owner, place, behaviours)\n");
    n = 0;
    for (int i = 1; i < (int)h.units.size() && n < 60; i++) {
        auto &u = h.units[i];
        if (!u.alive || u.owner != h.human) continue;
        printf("  u%d %s (%s) at %.1f,%.1f sel %x", i, h.text(u.type).c_str(), h.text(h.unitName(h.text(u.type))).c_str(), gx::fl(u.x), gx::fl(u.y), u.selected);
        for (auto &b : u.beh) printf(" %s*%d", h.text(b.first).c_str(), b.second);
        printf("\n");
        n++;
    }
    for (int i = 4; i < argc; i++) if (!strncmp(argv[i], "dump=", 5)) {                  // everything visible, for ui_shot.py
        FILE *f = fopen(argv[i] + 5, "wb");
        for (int c = 1; f && c < (int)h.controls.size(); c++) {
            if (!h.visible(c, h.human)) continue;
            float r[4];
            h.rect(c, h.human, 1280, 720, r);
            auto clean = [&](int p) { std::string s = h.text(h.prop(c, p, h.human)); for (auto &x : s) if (x == '\t' || x == '\n' || x == '\r') x = ' '; return s; };
            fprintf(f, "%d\t%d\t%d\t%d\t%.1f\t%.1f\t%.1f\t%.1f\t%d\t%d\t%s\t%s\t%s\n", c, h.controls[c].type, h.dialogs[h.controls[c].dialog].prio, h.prop(c, 35, h.human), r[0], r[1], r[2], r[3],
                    h.prop(c, 6, h.human), h.prop(c, 5, h.human), clean(3).c_str(), clean(4).c_str(), clean(1).c_str());
        }
        if (f) fclose(f);
    }
    printf("\n== units alive\n ");
    n = 0;
    for (auto &k : kinds) if (n++ < 40) printf(" %s:%d", k.first.c_str(), k.second);
    printf("\n");
    printf("\nkinds looked into:"); for (auto &k : h.cat.asked) printf(" %s", k.c_str()); printf("\n");
}
