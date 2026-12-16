// How long the graphics chip needs for each part of a picture: time stamps between the parts, read only once they have arrived, so nothing ever waits for them.
#pragma once
#include "gl.h"
#include <cstdint>
#include <functional>

double nowMs();

struct Meter {
    enum { SHADOW, GAP, SOLID, GROUND, MARKS, SEE, DUST, FACE, PARTS };
    double ms[PARTS] = {}, whole = 0;                           // sums since the last clear()
    int frames = 0, lost = 0;
    bool on = true;
    double rate = 1;                                            // ms on the wall for a million ticks of the chip: the one in the Switch does not count in nanoseconds
    std::function<void(int)> tap;                               // for tests: called with -1 at the start of a picture, then with every part that is done
    void start() {                                              // a new picture
        cur = nullptr;
        if (tap) tap(-1);
        if (!on || !pQueryCounter || !pGenQueries || !pGetQueryObjectuiv || !pGetQueryObjectui64v) return;
        if (!ring[0].q[0]) for (auto &r : ring) pGenQueries(PARTS + 1, r.q);
        collect();
        if (ring[next].busy) { lost++; return; }                // the chip is further behind than it ever should be: this picture is not timed
        cur = &ring[next];
        cur->cpu = nowMs(); cur->n = 0;
        pQueryCounter(cur->q[0], GL_TIMESTAMP);
    }
    void done(int part) {                                       // everything of this part has been handed over
        if (tap) tap(part);
        if (!cur || cur->n >= PARTS) return;
        cur->who[cur->n++] = part;
        pQueryCounter(cur->q[cur->n], GL_TIMESTAMP);
    }
    void end() { if (cur && cur->n) { cur->busy = true; next = (next + 1) % DEEP; } cur = nullptr; }
    void clear() { for (double &m : ms) m = 0; whole = 0; frames = lost = 0; }
    double busy() const { return whole - ms[GAP]; }              // without the time it waited for the window itself
    double each(int part) const { return frames ? ms[part] / frames : 0; }
    void collect();
private:
    enum { DEEP = 8 };
    struct Round { unsigned q[PARTS + 1]; int who[PARTS], n; bool busy; double cpu; } ring[DEEP] = {}, *cur = nullptr;
    int next = 0, last = 0;
    double cpu0 = 0;
    uint64_t t0 = 0;
};
inline void Meter::collect() {
    for (int k = 0; k < DEEP && ring[last].busy; k++) {
        Round &r = ring[last];
        unsigned there = 0;
        pGetQueryObjectuiv(r.q[r.n], GL_QUERY_RESULT_AVAILABLE, &there);
        if (!there) return;
        GLuint64 t[PARTS + 1] = {};
        for (int i = 0; i <= r.n; i++) pGetQueryObjectui64v(r.q[i], GL_QUERY_RESULT, &t[i]);
        r.busy = false; last = (last + 1) % DEEP;
        if (!t0 || t[0] < t0) { t0 = t[0]; cpu0 = r.cpu; }
        else if (r.cpu - cpu0 > 2000 && t[0] > t0) rate = (r.cpu - cpu0) / ((t[0] - t0) / 1e6);
        for (int i = 0; i < r.n; i++) if (t[i + 1] > t[i]) ms[r.who[i]] += (t[i + 1] - t[i]) / 1e6 * rate;
        if (t[r.n] > t[0]) whole += (t[r.n] - t[0]) / 1e6 * rate;
        frames++;
    }
}
