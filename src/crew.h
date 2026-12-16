// One helper thread that takes work off the thread that draws. Whatever it has not begun yet is done by the caller itself,
// so nothing ever waits for a helper that is kept off its core.
#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include "worker.h"

class Crew {
public:
    void start() { if (!th.joinable()) { quit = false; th.start([this] { loop(); }, 2, 0x100000, true); } }
    void stop() { { std::lock_guard<std::mutex> l(m); quit = true; } cv.notify_all(); th.join(); }
    ~Crew() { if (th.joinable()) stop(); }
    void begin(std::function<void()> f) { { std::lock_guard<std::mutex> l(m); job = std::move(f); waits = true; } if (th.joinable()) cv.notify_one(); }
    void wait() {
        std::unique_lock<std::mutex> l(m);
        if (waits) { waits = false; auto f = std::move(job); l.unlock(); f(); return; }
        done.wait(l, [this] { return !busy; });
    }
    template <class F> void each(int n, const F &f) {           // f(0) ... f(n - 1), in any order, on both threads
        if (n < 4) { for (int i = 0; i < n; i++) f(i); return; }
        std::atomic<int> next{0};
        auto run = [&] { for (int i; (i = next++) < n; ) f(i); };
        begin(run);
        run();
        wait();
    }
private:
    Worker th;
    std::mutex m;
    std::condition_variable cv, done;
    std::function<void()> job;
    bool waits = false, busy = false, quit = false;
    void loop() {
        std::unique_lock<std::mutex> l(m);
        for (;;) {
            cv.wait(l, [this] { return waits || quit; });
            if (quit) return;
            waits = false; busy = true;
            auto f = std::move(job);
            l.unlock();
            f();
            l.lock();
            busy = false;
            done.notify_one();
        }
    }
};
