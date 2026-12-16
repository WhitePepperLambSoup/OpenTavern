// The local pack: entries are read from the file when they are needed, or ahead of that by a thread of their own, in the order of the file and in big pieces.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "worker.h"

struct Pak {
    struct Entry { uint64_t at; uint32_t size, full; };          // place and length in the file, length unpacked
    FILE *fp = nullptr;
    mutable std::atomic<uint64_t> got{0};                        // bytes read so far
    std::unordered_map<std::string, Entry> f;
    bool open(const std::string &path);
    bool has(const std::string &n) const { return f.count(n) != 0; }
    std::vector<uint8_t> get(const std::string &n) const;
    std::string text(const std::string &n) const { auto d = get(n); return std::string(d.begin(), d.end()); }

    void ahead(std::vector<std::string> names);                  // begins to read these
    bool next(std::string &n, int wait = 0);                     // the next one that is there and that nobody has taken yet
    size_t passed() const;                                       // how many of them are dealt with
    size_t left() const { std::lock_guard<std::mutex> l(m); return coming.size(); }
    void stop();
    ~Pak() { stop(); }
    std::atomic<bool> playing{false};                            // small pieces from now on: the sounds come from the same card
    double card = 0, unpack = 0;                                 // ms the thread spent on each
    mutable double late = 0;                                     // ms others waited for it
    mutable int alone = 0;                                       // entries that were needed sooner than it got there

private:
    std::string file;
    std::vector<std::string> list;
    Worker th;
    mutable std::mutex m;
    mutable std::condition_variable cv;
    mutable std::unordered_map<std::string, size_t> coming;      // name -> place in the list
    mutable std::unordered_map<std::string, std::vector<uint8_t>> ready;
    std::deque<std::pair<size_t, std::string>> order;
    mutable size_t held = 0;
    mutable int hungry = 0;
    size_t done = 0;
    bool quit = false, over = true;
    void run();
};
