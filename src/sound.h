// Sound: recordings from the local pack (IMA ADPCM), mixed to 48 kHz stereo. Cues may come from any thread; mix() is called by the audio output.
// The output's thread must never wait: on a phone it has about 10 ms for each piece, and a piece that comes late is a crackle. So mix() takes
// no lock and neither takes nor frees memory. New voices and orders reach it through a ring, finished voices go back through another one,
// and the worker thread frees them; muting is a plain atomic value, a hush goes through the queue like any other order.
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
    std::atomic<int> slowest{0};                              // microseconds of the slowest mix since somebody set it to 0
    std::map<std::string, int> unknown;                       // asked for but not in the pack
    bool init(const std::string &pakFile);
    void cue(const Cue &c);
    void play(const std::string &id, float vol = 1) { Cue c; c.id = id; c.vol = vol; cue(c); }
    void listen(float x, float y, float dist) { lx = x; ly = y; ld = dist; }
    void mix(int16_t *out, int frames);                       // stereo, 48 kHz
    void drain();                                             // wait until every cue has been taken up (unattended checks)
    void hush() { { std::lock_guard<std::mutex> q(m); todo.clear(); Cue c; c.k = Cue::STOP; c.handle = HUSH_ALL; todo.push_back(c); } wake.notify_all(); }      // everything playing now fades away; what is cued later is not
    void stop();
    ~Sound();

private:
    struct Clip { int ch = 1, rate = 32000, block = 0, per = 0, blocks = 0; std::vector<uint8_t> d; };
    using ClipP = std::shared_ptr<Clip>;
    struct Entry { std::string cat; float v[2], p[2]; bool loop; std::vector<std::string> files; double last = -1e9; int turn = 0; };
    struct Voice {
        ClipP c; std::string id; int cat = -1, handle = 0, at = -1; double pos = 0, step = 1; float l = 1, r = 1, gain = 1, fade = 0; bool loop = false, music = false, gone = false;
        std::vector<int16_t> buf;                             // one block, with the last sample of the block before it in front: sized before it is handed over
    };
    enum { ADD, STOP, MUSIC_OUT, HUSH };
    static constexpr int HUSH_ALL = -2147483647 - 1;            // the handle of a stop that means everything; scripts only use counted handles
    struct Order { int k = ADD; Voice *v = nullptr; int handle = 0; };
    template <class T, unsigned N> struct Ring {              // one thread puts, one other thread gets
        T a[N];
        std::atomic<unsigned> in{0}, out{0};
        bool put(const T &x) { unsigned i = in.load(std::memory_order_relaxed); if (i - out.load(std::memory_order_acquire) >= N) return false; a[i % N] = x; in.store(i + 1, std::memory_order_release); return true; }
        bool get(T &x) { unsigned o = out.load(std::memory_order_relaxed); if (o == in.load(std::memory_order_acquire)) return false; x = a[o % N]; out.store(o + 1, std::memory_order_release); return true; }
    };
    Pak pak;
    std::unordered_map<std::string, Entry> entries;
    std::unordered_map<std::string, std::vector<std::string>> tracks;
    std::unordered_map<std::string, int> cats;                // category -> its bit in mutedCats; the worker's
    std::list<std::pair<std::string, ClipP>> cache;
    size_t held = 0;
    std::mutex m;
    std::condition_variable wake;
    std::vector<Cue> todo;
    bool busy = false;
    Ring<Order, 1024> orders;                                 // the worker to the output
    Ring<Voice *, 1024> finished;                             // the output back to the worker
    Voice *live[64] = {};                                     // the output's own
    int lives = 0;
    float sum[2 * 1024];
    std::atomic<uint64_t> mutedCats{0};
    std::string track;
    std::atomic<bool> quit{false}, songOver{false};
    std::atomic<int64_t> mixed{0};
    std::atomic<float> lx{84}, ly{124}, ld{34};
    Worker th;
    uint32_t seed = 99;
    float any() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.f; }
    ClipP clip(const std::string &file);
    int cat(const std::string &name);
    void take(const Cue &c);
    void song();
    void send(const Order &o);                                // worker: into the ring; a voice that does not fit is dropped here
    void sweep();                                             // worker: frees what came back
    void admit(Voice *v);                                     // output
    void retire(Voice *v);                                    // output
    void mixSome(int16_t *out, int frames);
    static bool decode(Voice &v, int block);
};
