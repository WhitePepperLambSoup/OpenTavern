// A thread with a place of its own. The Switch starts threads on the caller's core and with a small stack unless told otherwise.
#pragma once
#include <functional>
#ifdef __SWITCH__
#include <switch.h>
class Worker {
public:
    void start(std::function<void()> fn, int core, size_t stack = 0x400000, bool yields = false) {
        f = std::move(fn);
        if (R_FAILED(threadCreate(&t, [](void *p) { ((Worker *)p)->f(); }, this, nullptr, stack, core == 2 && !yields ? 0x2B : 0x2C, core))) return;
        on = R_SUCCEEDED(threadStart(&t));
        if (!on) threadClose(&t);
    }
    void join() { if (on) { threadWaitForExit(&t); threadClose(&t); on = false; } }
    bool joinable() const { return on; }
private:
    Thread t;
    std::function<void()> f;
    bool on = false;
};
#elif defined(__ANDROID__) || defined(__APPLE__)
#include <pthread.h>
class Worker {
public:
    void start(std::function<void()> fn, int = 0, size_t stack = 0, bool = false) {      // which core it runs on is the system's business, the stack is not: a thread gets 1 MB on Android, 512 KB on iOS
        f = std::move(fn);
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, stack < 0x100000 ? 0x100000 : stack);
        on = !pthread_create(&t, &a, [](void *p) -> void * { ((Worker *)p)->f(); return nullptr; }, this);
        pthread_attr_destroy(&a);
    }
    void join() { if (on) { pthread_join(t, nullptr); on = false; } }
    bool joinable() const { return on; }
private:
    pthread_t t;
    std::function<void()> f;
    bool on = false;
};
#else
#include <thread>
class Worker {
public:
    void start(std::function<void()> fn, int = 0, size_t = 0, bool = false) { t = std::thread(std::move(fn)); }
    void join() { if (t.joinable()) t.join(); }
    bool joinable() const { return t.joinable(); }
private:
    std::thread t;
};
#endif
