// Answers questions about the merged game data.  usage: ask <work> <src> <file with lines "kind id path">   or   ask <work> <src> autocast <file with unit types>
#include "host.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
int main(int argc, char **argv) {
    std::string work = argv[1], src = argv[2];
    Host h;
    std::vector<std::string> roots, data;
#include "paths.inc"
    h.load(roots, data, work + "/map");
    bool autos = !strcmp(argv[3], "autocast");
    std::ifstream f(argv[autos ? 4 : 3]);
    std::string l;
    std::map<std::string, std::string> who;
    while (std::getline(f, l)) {
        std::istringstream s(l);
        if (autos) {
            std::string u; s >> u;
            for (auto x : h.cat.list("unit", u, "AbilArray")) if (auto a = x->get("Link")) who[*a] += " " + u;
            continue;
        }
        std::string k, id, p; s >> k >> id >> p;
        printf("%s %s %s = %s\n", k.c_str(), id.c_str(), p.c_str(), h.cat.field(k, id, p).c_str());
    }
    for (auto &a : who) {
        auto e = h.cat.find("abil", a.first);
        if (!e) continue;
        auto g = [&](const char *p) { return h.cat.field("abil", a.first, p); };
        if (g("Flags[AutoCast]") != "1") continue;
        printf("%s %s on=%s acquire=%s range=%s cast=%s filters=%s cost=%s cd=%s effect=%s valid=", e->cls.c_str(), a.first.c_str(), g("Flags[AutoCastOn]").c_str(), g("AutoCastAcquireLevel").c_str(), g("AutoCastRange").c_str(), g("Range[0]").c_str(), g("AutoCastFilters").c_str(), g("Cost[0].Vital[Energy]").c_str(), g("Cost[0].Cooldown.TimeUse").c_str(), g("Effect[0]").c_str());
        for (auto x : h.cat.list("abil", a.first, "AutoCastValidatorArray")) if (auto v = x->get("value")) printf("%s ", v->c_str());
        printf("|%s\n", a.second.substr(0, 90).c_str());
    }
}
