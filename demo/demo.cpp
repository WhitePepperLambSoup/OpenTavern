// Loads the small example in this folder and lets its two sides fight. Needs no game files.
// usage: demo [folder]      exit code 0: it compiled, ran without script errors, and one side won
#include "../src/battle.h"
#include <cstdio>

int main(int argc, char **argv) {
    const std::string dir = argc > 1 ? argv[1] : "demo";
    Host h;
    const bool ok = h.load({dir}, {dir}, dir);
    printf("%s: %zu data entries, %zu script functions\n", ok ? "loaded" : "FAILED to load", h.cat.size(), h.vm.funcs.size());
    for (auto &e : h.vm.errors) printf("  %s\n", e.c_str());
    if (!ok) return 1;
    h.begin();
    size_t said = 0;
    bool won = false, wrong = false;
    for (int s = 0; s < 180 && !won; s++) {
        h.advance(1000);
        for (; said < h.log.size(); said++) {
            puts(h.log[said].c_str());
            won = won || h.log[said].find("winner:") != std::string::npos;
            wrong = wrong || h.log[said].find("WRONG") != std::string::npos;
        }
    }
    auto &b = *h.battle;
    printf("shots %lld, missiles %lld, hits %lld, damage %.0f, deaths %lld, script errors %zu\n", (long long)b.shots, (long long)b.launched, (long long)b.hits, b.total, (long long)b.deaths, h.errorCount.size());
    if (!won) puts("FAILED: nobody won");
    return !won || wrong || !h.errorCount.empty();
}
