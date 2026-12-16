// The local pack: entries are read from the file when they are needed.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

struct Pak {
    FILE *fp = nullptr;
    mutable uint64_t got = 0;                                   // bytes read so far
    std::unordered_map<std::string, std::pair<uint64_t, uint32_t>> f;
    bool open(const std::string &path);
    bool has(const std::string &n) const { return f.count(n) != 0; }
    std::vector<uint8_t> get(const std::string &n) const;
    std::string text(const std::string &n) const { auto d = get(n); return std::string(d.begin(), d.end()); }
};
