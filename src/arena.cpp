// Practice matches between computer players, without pictures.
// usage: arena <work> <src> <seed> <max game seconds> [option=value ...]    ai.N.key=value sets a trait of player N, ai.key=value of all
//        net=file   net2=file ...   networks (brain.cpp); ai.N.net=2 plays with the second one, ai.N.net=0 with the written rules
//        weights=file   what players know (else weights.tsv of <src>)   weights2=file, weights3=file ...   what players with learned=2, 3 ... know, to compare files in one match
#include "battle.h"
#include "brain.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

int main(int argc, char **argv) {
    if (argc < 5) return 2;
    std::string work = argv[1], src = argv[2], weights;
    std::map<std::string, std::string> others, nets;
    Host h;
    std::vector<std::string> roots, data;
#include "paths.inc"
    for (int i = 5; i < argc; i++) { std::string o = argv[i]; size_t q = o.find('='); if (q == std::string::npos) continue; if (o.substr(0, 3) == "net" && q < 5) nets[o.substr(0, q)] = o.substr(q + 1); else if (o.substr(0, q) == "weights") weights = o.substr(q + 1); else if (q == 8 && o.substr(0, 7) == "weights") others[o.substr(7, 1) + ":"] = o.substr(q + 1); else h.options[o.substr(0, q)] = o.substr(q + 1); }
    h.options["ai.report"] = "1"; h.options["ai.unready"] = "1";
    h.allComputers = true;
    h.seed = (uint32_t)atoi(argv[3]) * 2654435761u + 77;
    if (!weights.empty() && !h.loadWeights(weights)) { printf("FAILED: no %s\n", weights.c_str()); return 1; }
    if (!h.load(roots, data, work + "/map")) { printf("FAILED\n"); return 1; }
    for (auto &o : others) if (!h.loadWeights(o.second, o.first)) { printf("FAILED: no %s\n", o.second.c_str()); return 1; }
    auto br = brain::attach(h);
    br->dice = h.seed | 1;
    for (auto &o : nets) { auto n = std::make_shared<brain::Net>(); if (!n->load(o.second)) { printf("FAILED: no %s\n", o.second.c_str()); return 1; } br->nets.push_back(n); }
    h.begin();
    auto g = [&](const char *hex, int i) { auto a = h.vm.globalAt.find(hex); return a == h.vm.globalAt.end() ? -999 : h.vm.mem[a->second + i]; };
    const char *life = "gv_playerHP", *rank = "gv_e78EA9E5AEB6E69C80E7BB88E5908DE6ACA1", *round = "gv_e59B9EE59088E695B0";
    int sec = 0, alive = 8, last[9] = {};
    for (; sec < atoi(argv[4]) && (alive > 1 || sec < 120); sec++) {
        h.advance(1000);
        if (sec < 120) continue;
        alive = 0;
        for (int p = 1; p <= 8; p++) if (g(life, p) > 0) { alive++; last[p] = sec; }
    }
    h.advance(20000);                                           // the last fight is settled
    std::vector<std::pair<int, int>> order;
    for (int p = 1; p <= 8; p++) order.push_back({-(g(life, p) > 0 ? 1000000 + g(life, p) : g(rank, p) > 0 ? 1000 - g(rank, p) : last[p] / 1000), p});
    std::sort(order.begin(), order.end());
    printf("match %s: %d s, round %d, errors %zu\n", argv[3], sec, g(round, 0), h.errorCount.size());
    for (auto &e : h.errorCount) printf("error\t%s\t%d\n", e.first.substr(0, 200).c_str(), (int)e.second);
    for (size_t i = 0; i < order.size(); i++) printf("place\t%zu\t%d\t%d\n", i + 1, order[i].second, g(life, order[i].second));
    for (auto &r : h.reports) printf("%s\n", r.c_str());
    return 0;
}
