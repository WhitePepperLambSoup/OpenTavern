// Sound: recordings from the local pack (IMA ADPCM), mixed to 48 kHz stereo. Cues may come from any thread; mix() is called by the audio output.
#pragma once
#include "host.h"
#include "pak.h"
#include <atomic>
#include <condition_variable>
#include <list>
#include <mutex>
#include <thread>
#include "worker.h"

class Sound {
public:
    std::atomic<float> master{1}, music{.45f};
    std::atomic<int> playing{0}, started{0}, dropped{0};
    std::map<std::string, int> unknown;                       // asked for but not in the pack
    bool init(const std::string &pakFile);
    void cue(const Cue &c);
    void play(const std::string &id, float vol = 1) { Cue c; c.id = id; c.vol = vol; cue(c); }
    void listen(float x, float y, float dist) { lx = x; ly = y; ld = dist; }
    void mix(int16_t *out, int frames);                       // stereo, 48 kHz
    void drain();                                             // wait until every cue has been taken up (unattended checks)
    void hush() { { std::lock_guard<std::mutex> q(m); todo.clear(); } std::lock_guard<std::mutex> q(vm); for (auto &v : voices) v.fade = 1 / 9600.f; }      // everything fades away
    void stop();
    ~Sound() { stop(); }

private:
    struct Clip { int ch = 1, rate = 32000, block = 0, per = 0, blocks = 0; std::vector<uint8_t> d; };
    using ClipP = std::shared_ptr<Clip>;
    struct Entry { std::string cat; float v[2], p[2]; bool loop; std::vector<std::string> files; double last = -1e9; int turn = 0; };
    struct Voice {
        ClipP c; std::string id, cat; int handle = 0, at = -1, n = 0; double pos = 0, step = 1; float l = 1, r = 1, gain = 1, fade = 0; bool loop = false, music = false, gone = false;
        std::vector<int16_t> buf;                             // one block, with the last sample of the block before it in front
    };
    Pak pak;
    std::unordered_map<std::string, Entry> entries;
    std::unordered_map<std::string, std::vector<std::string>> tracks;
    std::list<std::pair<std::string, ClipP>> cache;
    size_t held = 0;
    std::mutex m, vm;
    std::condition_variable wake;
    std::vector<Cue> todo;
    bool busy = false;
    std::vector<Voice> voices;
    std::set<std::string> muted;
    std::string track;
    std::atomic<bool> quit{false}, songOver{false};
    std::atomic<int64_t> mixed{0};
    std::atomic<float> lx{84}, ly{124}, ld{34};
    Worker th;
    uint32_t seed = 99;
    float any() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.f; }
    ClipP clip(const std::string &file);
    void take(const Cue &c);
    void song();
    static bool decode(Voice &v, int block);
};
