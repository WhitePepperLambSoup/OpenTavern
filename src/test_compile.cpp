// Compiles a map's script and reports which engine functions it needs.
// usage: test_compile <MapScript name> <dir> [<dir> ...]      (directories searched for includes, in order)
#include "galaxy.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>

int main(int argc, char **argv) {
    gx::VM vm;
    vm.loader = [&](const std::string &name, std::string &out) {
        std::string n = name;
        if (n.size() < 7 || n.substr(n.size() - 7) != ".galaxy") n += ".galaxy";
        for (int i = 2; i < argc; i++) {
            const std::string path = std::string(argv[i]) + "/" + n;
            std::ifstream f(path.c_str(), std::ios::binary);
            if (!f) continue;
            std::stringstream s;
            s << f.rdbuf();
            out = s.str();
            return true;
        }
        return false;
    };
    auto a = std::chrono::steady_clock::now();
    bool ok = vm.compile(argv[1]);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    size_t natives = 0, defined = 0;
    for (auto &f : vm.funcs) { natives += f.native; defined += f.defined; }
    printf("%s in %.0f ms: %zu files, %zu functions, %zu natives declared, %zu structs, %zu code words, %zu global slots\n",
           ok ? "COMPILED" : "FAILED", ms, vm.files.size() - 1, defined, natives, vm.structs.size(), vm.code.size(), vm.mem.size());
    for (size_t i = 0; i < vm.errors.size() && i < 12; i++) printf("  %s\n", vm.errors[i].c_str());
    return !ok;
}
