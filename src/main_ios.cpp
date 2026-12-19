// The iOS build, the game's half: log, crash reports, the loop of pictures, touch and pad. ios/Shell.mm is the half that talks to the system.
// The pack, the rules and the trained numbers lie in the app; a file of the same name in its Documents folder goes first.
#include "game.h"
#include "../ios/shell.h"
#include <cmath>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <exception>
#include <execinfo.h>
#include <mach/mach.h>
#include <os/log.h>
#include <os/proc.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

static_assert(PAD_A == Input::A && PAD_B == Input::B && PAD_X == Input::X && PAD_Y == Input::Y && PAD_L == Input::L && PAD_R == Input::R && PAD_ZL == Input::ZL && PAD_ZR == Input::ZR, "pad");
static_assert(PAD_PLUS == Input::PLUS && PAD_MINUS == Input::MINUS && PAD_LS == Input::LS && PAD_RS == Input::RS && PAD_LEFT == Input::LEFT && PAD_RIGHT == Input::RIGHT && PAD_UP == Input::UP && PAD_DOWN == Input::DOWN, "pad");

// ---------------------------------------------------------------- log
static FILE *logFile;
static int logFd = -1;
static std::mutex logLock;
static double born;
static std::string dir, bundle;                                 // Documents, which the Files app shows; the app itself
static void say(const char *f, ...) {
    char t[2048];
    va_list a;
    va_start(a, f);
    vsnprintf(t, sizeof t, f, a);
    va_end(a);
    std::lock_guard<std::mutex> l(logLock);
    if (logFile) { fprintf(logFile, "%8.2f  %s\n", (nowMs() - born) / 1000, t); fflush(logFile); }
    os_log(OS_LOG_DEFAULT, "tavern: %{public}s", t);
}
extern "C" void tavernNote(const char *t) { say("%s", t); }
static size_t memUsed() {                                       // MB the system counts against this app, pictures included
    task_vm_info_data_t i;
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n) == KERN_SUCCESS ? (size_t)(i.phys_footprint >> 20) : 0;
}
static size_t memLeft() { return os_proc_available_memory() >> 20; }      // before the system ends the app

// ---------------------------------------------------------------- what is written when something goes wrong
static pthread_t crew[2];                                       // picture, game
static std::atomic<bool> crewKnown[2];
static const char *crewName[] = {"picture", "game"};
static void place(char *o, size_t n, size_t &k, uintptr_t a) {  // OpenTavern+offset: 0x100000000 + offset is the address in the .dSYM
    Dl_info d = {};
    if (k + 100 > n) return;
    if (dladdr((void *)a, &d) && d.dli_fname) { const char *s = strrchr(d.dli_fname, '/'); k += snprintf(o + k, n - k, " %s+%llx", s ? s + 1 : d.dli_fname, (unsigned long long)(a - (uintptr_t)d.dli_fbase)); }
    else k += snprintf(o + k, n - k, " ?%llx", (unsigned long long)a);
}
static void trail(const char *what, void *c) {                  // takes no memory of its own: that may be what is damaged
    static char o[6000];
    void *pc[48];
    const int n = backtrace(pc, 48);
    size_t k = snprintf(o, sizeof o, "%8.2f  %s\n ", (nowMs() - born) / 1000, what);
#if defined(__arm64__)
    if (c) {
        auto *u = (ucontext_t *)c;
        k += snprintf(o + k, sizeof o - k, " pc");
        place(o, sizeof o, k, (uintptr_t)__darwin_arm_thread_state64_get_pc(u->uc_mcontext->__ss));
        k += snprintf(o + k, sizeof o - k, ", lr");
        place(o, sizeof o, k, (uintptr_t)__darwin_arm_thread_state64_get_lr(u->uc_mcontext->__ss));
        k += snprintf(o + k, sizeof o - k, "\n ");
    }
#endif
    for (int i = 0; i < n; i++) place(o, sizeof o, k, (uintptr_t)pc[i]);
    k += snprintf(o + k, sizeof o - k, "\n");
    if (logFd >= 0) { write(logFd, o, k); fsync(logFd); }
    os_log_error(OS_LOG_DEFAULT, "tavern: %{public}s", o);
}
static struct sigaction before[64];
static void fell(int sig, siginfo_t *i, void *c) {
    static std::atomic<int> times{0};
    if (!times++) {
        char t[160];
        const pthread_t me = pthread_self();
        const char *who = "other";
        for (int k = 0; k < 2; k++) if (crewKnown[k] && pthread_equal(me, crew[k])) who = crewName[k];
        snprintf(t, sizeof t, "CRASH in the %s thread: %s, address %llx", who, strsignal(sig), (unsigned long long)(uintptr_t)i->si_addr);
        trail(t, c);
    }
    sigaction(sig, &before[sig], nullptr);                      // and now the system's own report
    if (i->si_code <= 0) raise(sig);
}
static void stands(int, siginfo_t *, void *c) { const int e = errno; trail("  it is at", c); errno = e; }
static void alarms() {
    struct sigaction a = {};
    a.sa_sigaction = fell; a.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP}) sigaction(s, &a, &before[s]);
    a.sa_sigaction = stands;
    sigaction(SIGUSR2, &a, nullptr);
    std::set_terminate([] {
        try { if (auto e = std::current_exception()) std::rethrow_exception(e); } catch (const std::exception &x) { say("unhandled error: %s", x.what()); } catch (...) { say("unhandled error"); }
        abort();
    });
}

// ---------------------------------------------------------------- files: the Documents folder first, then the app
static FILE *data(const char *path) {
    if (FILE *f = fopen(path, "rb")) return f;
    const char *n = strrchr(path, '/');
    return fopen((bundle + "/" + (n ? n + 1 : path)).c_str(), "rb");
}

// ---------------------------------------------------------------- what the system's thread tells the game
struct Finger { int id; float x, y; bool seen, gone; };
static struct {
    std::mutex m;
    std::condition_variable cv;
    int wide = 0, high = 0, turn = 0, turnHave = -1;           // the layer's size in pixels; counts the changes
    bool away = false, parked = false, over = false, running = false, have = false;
    uint64_t tick = 0;                                          // pictures the screen was ready for
    std::vector<Finger> fingers;
    bool taken = false;
    int pad = 0, hit = 0;                                       // held now; pushed since the last picture, even if let go already
    float axis[8] = {};
} sys;
static std::atomic<bool> asleep{false}, silent{false};          // nobody is looking: no sound, no time
static std::atomic<int> phase{0};                               // 0 loading, 1 playing, 2 leaving
static Game *game;

extern "C" void tavernWindow(int w, int h) {
    std::lock_guard<std::mutex> l(sys.m);
    if (w == sys.wide && h == sys.high) return;
    sys.wide = w; sys.high = h; sys.turn++;
    sys.cv.notify_all();
}
extern "C" void tavernAway(int yes) {
    std::unique_lock<std::mutex> l(sys.m);
    sys.away = yes; sys.pad = sys.hit = 0; memset(sys.axis, 0, sizeof sys.axis);
    sys.cv.notify_all();
    if (yes && sys.running) sys.cv.wait_for(l, std::chrono::seconds(2), [] { return sys.parked || sys.over; });     // iOS ends an app that draws while it is not seen
}
extern "C" void tavernTick() { std::lock_guard<std::mutex> l(sys.m); sys.tick++; sys.cv.notify_all(); }
extern "C" void tavernTouch(int what, int id, float x, float y) {
    std::lock_guard<std::mutex> l(sys.m);
    if (what == 3) { sys.fingers.clear(); sys.taken = true; return; }
    Finger *f = nullptr;
    for (auto &q : sys.fingers) if (q.id == id && !q.gone) f = &q;
    if (what == 0) { if (!f && sys.fingers.size() < 8) sys.fingers.push_back({id, x, y, false, false}); return; }
    if (!f) return;
    f->x = x; f->y = y;
    if (what != 2) return;
    if (f->seen) sys.fingers.erase(sys.fingers.begin() + (f - sys.fingers.data())); else f->gone = true;
}
extern "C" void tavernPad(int buttons, const float *axes) {
    std::lock_guard<std::mutex> l(sys.m);
    sys.pad = buttons; sys.hit |= buttons;
    memcpy(sys.axis, axes, sizeof sys.axis);
}
extern "C" void tavernMix(int16_t *out, int frames) {
    if (!game || asleep || silent || phase != 1) { memset(out, 0, (size_t)frames * 4); return; }
    game->sound.mix(out, frames);
}

// ---------------------------------------------------------------- display
static unsigned fbo, color, depth;
static unsigned msFbo, msColor, msDepth;                       // the picture with several samples a pixel, folded into fbo when shown
static int samples = 0, samplesHave = 0;
static int W = 1280, H = 720;
static bool astc = true;
static bool display() {
    if (!shellContext()) { say("no graphics context"); return false; }
    say("graphics: %s, %s, %s", (const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    const char *ext = (const char *)glGetString(GL_EXTENSIONS), *v = (const char *)glGetString(GL_VERSION);
    if (!v || strncmp(v, "OpenGL ES ", 10) || atoi(v + 10) < 3) { say("OpenGL ES 3 is not there"); return false; }
    astc = ext && (strstr(ext, "texture_compression_astc_ldr") || strstr(ext, "texture_compression_astc"));
    if (!astc) say("pictures in ASTC are not among its extensions");
    glGenFramebuffers(1, &fbo); glGenRenderbuffers(1, &color); glGenRenderbuffers(1, &depth);
    return true;
}
// Is there a layer to draw into? Gets its memory anew when it changed size. wait: sleeps as long as there is none or the app is not seen.
static bool window(bool wait) {
    std::unique_lock<std::mutex> l(sys.m);
    for (;;) {
        if (sys.over) return false;
        if (sys.away) {
            if (!sys.parked) {                                  // everything given to the chip is done before the system takes the screen away
                l.unlock(); glFinish(); l.lock();
                sys.parked = true; sys.cv.notify_all();
                continue;
            }
            if (!wait) return false;
            sys.cv.wait_for(l, std::chrono::milliseconds(500));
            continue;
        }
        sys.parked = false;
        if ((sys.turn != sys.turnHave || samples != samplesHave) && sys.wide > 0 && sys.high > 0) {
            const int turn = sys.turn;
            l.unlock();
            int w = 0, h = 0;
            GLenum st = 0;
            if (shellStorage(color, &w, &h) && w > 0 && h > 0) {
                glBindRenderbuffer(GL_RENDERBUFFER, depth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
                glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
                st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            }
            int ms = 0;
            if (st == GL_FRAMEBUFFER_COMPLETE && samples > 0) {
                GLint most = 0;
                glGetIntegerv(GL_MAX_SAMPLES, &most);
                ms = std::min(samples, (int)most);
                if (!msFbo) { glGenFramebuffers(1, &msFbo); glGenRenderbuffers(1, &msColor); glGenRenderbuffers(1, &msDepth); }
                glBindRenderbuffer(GL_RENDERBUFFER, msColor); glRenderbufferStorageMultisample(GL_RENDERBUFFER, ms, GL_RGBA8, w, h);
                glBindRenderbuffer(GL_RENDERBUFFER, msDepth); glRenderbufferStorageMultisample(GL_RENDERBUFFER, ms, GL_DEPTH24_STENCIL8, w, h);
                glBindFramebuffer(GL_FRAMEBUFFER, msFbo);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msColor);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, msDepth);
                const GLenum s2 = glCheckFramebufferStatus(GL_FRAMEBUFFER);
                if (s2 != GL_FRAMEBUFFER_COMPLETE) { say("no picture with %d samples: %x", ms, s2); ms = 0; }
            } else if (msFbo) {                                 // the memory of the samples is not kept when they are not wanted
                glBindRenderbuffer(GL_RENDERBUFFER, msColor); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 1, 1);
                glBindRenderbuffer(GL_RENDERBUFFER, msDepth); glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, 1, 1);
            }
            l.lock();
            sys.turnHave = turn;                                // tried; the next change of size tries again
            samplesHave = samples;
            sys.have = st == GL_FRAMEBUFFER_COMPLETE;
            if (sys.have) { W = w; H = h; glScreen = ms ? msFbo : fbo; say("window %dx%d, %d samples a pixel", w, h, ms ? ms : 1); } else say("no window: %x, %dx%d", st, w, h);
            continue;
        }
        if (sys.have) return true;
        if (!wait) return false;
        sys.cv.wait_for(l, std::chrono::milliseconds(500));
    }
}
static bool show() {
    static const GLenum gone[] = {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT}, all[] = {GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT};
    if (glScreen == msFbo && msFbo) {                           // the samples folded into the picture that is shown, then forgotten
        glBindFramebuffer(GL_READ_FRAMEBUFFER, msFbo); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 3, all);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, gone);           // the chip need not write them out
    if (shellPresent(color)) return true;
    static int said;
    if (said++ < 5) say("picture not shown: gl error %x", glGetError());
    return true;
}
static void waitScreen(uint64_t &seen) {                        // no more pictures than the screen shows
    std::unique_lock<std::mutex> l(sys.m);
    sys.cv.wait_for(l, std::chrono::milliseconds(34), [&] { return sys.tick != seen || sys.away || sys.over; });
    seen = sys.tick;
}

// ---------------------------------------------------------------- the game
static std::atomic<uint32_t> beat{0};                           // pictures shown
static void watch() {                                           // looks whether picture and game still move; if one stands still, its place goes into the log
    uint32_t wasBeat = 0; int64_t wasNow = -1;
    int still[2] = {}, told[2] = {}, going = 0;
    while (!silent) {
        usleep(500000);
        if (phase == 2) { if (++going == 16) { say("did not stop in time"); _exit(0); } continue; }
        if (phase != 1 || asleep || game->renewing) { still[0] = still[1] = 0; continue; }
        uint32_t b = beat; int64_t n = *(volatile decltype(game->h.now) *)&game->h.now;
        still[0] = b == wasBeat ? still[0] + 1 : 0; still[1] = n == wasNow ? still[1] + 1 : 0;
        wasBeat = b; wasNow = n;
        for (int i = 0; i < 2; i++) if ((still[i] == 12 || still[i] == 60) && told[i]++ < 5 && crewKnown[i]) {
            say("STUCK: the %s thread has not moved for %d seconds", crewName[i], still[i] / 2);
            pthread_kill(crew[i], SIGUSR2);
        }
    }
}
static void sorry(const char *title, const std::string &text) { say("stopped: %s: %s", title, text.c_str()); shellSorry(title, text.c_str()); }
static double ran() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }     // ms this thread has really been at work
static Input input() {
    Input in;
    std::lock_guard<std::mutex> l(sys.m);
    for (auto &f : sys.fingers) { in.touch.push_back({f.id, f.x, f.y}); f.seen = true; }
    sys.fingers.erase(std::remove_if(sys.fingers.begin(), sys.fingers.end(), [](const Finger &f) { return f.gone; }), sys.fingers.end());       // even the shortest tap is there for one picture
    in.taken = sys.taken;
    sys.taken = false;
    in.pad = sys.pad | sys.hit; sys.hit = 0;
    const float *a = sys.axis;
    auto axis = [](float q) { return fabsf(q) < .16f ? 0.f : (q - (q > 0 ? .16f : -.16f)) / .84f; };
    in.lx = axis(a[0]); in.ly = -axis(a[1]); in.rx = axis(a[2]); in.ry = -axis(a[3]);
    if (a[6] > .5f) in.pad |= Input::ZL; if (a[7] > .5f) in.pad |= Input::ZR;
    return in;
}
static void play(std::string args) {
    crew[0] = pthread_self(); crewKnown[0] = true;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    static Game g;
    static Front f(g);
    game = &g;
    auto option = [&](const char *name) { size_t p = args.find(name); return p == std::string::npos ? 0 : atoi(args.c_str() + p + strlen(name)); };      // for tests: fast=<second to run ahead to> seed=<n> fault=<1 falls, 2 stands still> selftest=1
    const int fast = option("fast="), seed = option("seed="), fault = option("fault="), selftest = option("selftest=");
    Worker guard;
    auto end = [&](bool leave) {
        phase = 2;
        g.stop();
        silent = true;
        shellSound(0);
        f.pak.stop();
        f.r.crew.stop();
        guard.join();
        { std::lock_guard<std::mutex> l(sys.m); sys.over = true; sys.cv.notify_all(); }
        say("ended");
        if (leave) shellLeave();
    };
    if (!display()) return sorry("无法启动", "这台设备的图形芯片不支持所需的功能（OpenGL ES 3.0）。");
    window(true);
    if (selftest) {                                             // without the game's files: every program of the start, and a few pictures
        std::string e;
        if (!glStart([](const char *n) { return dlsym(RTLD_DEFAULT, n); }, e)) say("self test: %s", e.c_str());
        else say("self test: %s; gl error %x", f.r.trial().c_str(), glGetError());
        uint64_t seen = 0;
        for (int i = 0; i < 60 && window(true); i++) {
            waitScreen(seen);
            glBindFramebuffer(GL_FRAMEBUFFER, glScreen); glViewport(0, 0, W, H);
            glClearColor(.06f, .12f + i * .004f, .2f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            show();
        }
        say("self test: 60 pictures shown, %dx%d, gl error %x, memory %zu MB, %zu MB left", W, H, glGetError(), memUsed(), memLeft());
        samples = 4;                                            // the finest picture quality: four samples a pixel, folded when shown
        int shown = 0;
        for (int i = 0; i < 30 && window(true); i++, shown++) {
            waitScreen(seen);
            glBindFramebuffer(GL_FRAMEBUFFER, glScreen); glViewport(0, 0, W, H);
            glClearColor(.2f, .12f, .06f + i * .004f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            show();
        }
        say("self test: %d pictures with %s, gl error %x", shown, glScreen == msFbo && msFbo ? "several samples a pixel" : "one sample a pixel", glGetError());
        samples = 0;
        window(true);
    }
    if (!astc && !selftest) return sorry("无法启动", "这台设备的图形芯片不支持 ASTC 贴图（需要 A8 或更新的芯片）。");
    FILE *q = openData((dir + "/tavern.pak").c_str());
    if (!q) return sorry("缺少游戏文件", "还没有 tavern.pak。\n\n把 tavern.pak、tavern.rules 和 brain.net 放进本程序的文件夹：用数据线从电脑传，或者在“文件”应用里放到“我的 iPhone”下的本程序文件夹。");
    fclose(q);
    for (const char *o : {"1=0001", "2=0001", "3=0002", "4=0002", "5=0001", "6=0001", "7=0001"}) g.h.options[std::string(o, 1)] = o + 2;
    g.h.bankDir = dir + "/save";
    mkdir(g.h.bankDir.c_str(), 0777);
    g.h.seed = seed ? seed : (uint32_t)(time(nullptr) * 2654435761u ^ getpid()) | 1;
    g.autoCamera = true;
    g.note = [](const std::string &s) { if (!crewKnown[1] && !pthread_equal(pthread_self(), crew[0])) { crew[1] = pthread_self(); crewKnown[1] = true; } say("%s", s.c_str()); };
    f.ui.padHelp = f.ui.phone = true;
    std::string err;
    double drew = 0;
    const double t0 = nowMs();
    auto loading = [&](float) {
        if (nowMs() - drew < 50) return;
        drew = nowMs();
        if (!window(true)) return;                              // while the app is not seen, nothing is given to the chip
        glBindFramebuffer(GL_FRAMEBUFFER, glScreen); glViewport(0, 0, W, H);
        f.ui.loading(f.r.loaded() * .95f, "正在载入", W, H);
        show();
    };
    guard.start([] { watch(); });
    uint64_t mem = 0;                                           // a device with plenty of memory has a strong chip too: a sharper picture to begin with
    size_t len = sizeof mem;
    if (!sysctlbyname("hw.memsize", &mem, &len, nullptr, 0) && mem >= (6ull << 30)) g.picture = 2;
    g.start(dir, "");                                           // the rules on a second core while this one fills the graphics memory
    f.r.later = true;
    if (!f.init(dir + "/tavern.pak", [](const char *n) { return dlsym(RTLD_DEFAULT, n); }, err, loading)) { sorry("图形初始化失败", err); return end(false); }
    if (g.maker.looks.empty()) { sorry("游戏文件版本不对", "tavern.pak 与程序版本不一致。"); return end(false); }
    say("what there is known after %.1f s", (nowMs() - t0) / 1000);
    shellSound(1);
    for (bool enough = false; !g.failed; loading(1)) {
        SceneP a, b;
        if (!window(true)) return end(false);
        if (!enough && f.r.loaded() >= 1) { enough = true; say("enough for the first picture after %.1f s, memory %zu MB, %zu MB left, gl error %x: %s", (nowMs() - t0) / 1000, memUsed(), memLeft(), glGetError(), f.r.story().c_str()); }
        if (enough && g.scenes(a, b) && a != b) break;
        if (!f.r.load(60, err)) { sorry("图形初始化失败", err); return end(false); }
        if (f.r.whole()) usleep(10000);
    }
    if (g.failed) { sorry("规则载入失败", "tavern.rules 无法使用：" + g.error); return end(false); }
    say("game running after %.1f s, memory %zu MB, %zu MB left", (nowMs() - t0) / 1000, memUsed(), memLeft());
    f.pak.playing = true;
    double prev = nowMs(), noted = prev, sum = 0, worst = 0, waited = 0, drawing = 0;
    int frames = 0, heavy = 0, picture = -1;
    uint64_t seen = 0;
    struct { double from, frame = 0, wait = 0, up = 0, patience = 6000; int n = 0, calm = 0; } ease;       // how easy the picture is made: looked at every half second, in both directions
    ease.from = prev;
    phase = 1;
    while (!f.leave) {
        if (!window(false)) {                                   // away: the match waits
            const float speed = g.speed;
            g.speed = 0; asleep = true;
            say("away, memory %zu MB", memUsed());
            const bool again = window(true);
            asleep = false; g.speed = speed;
            if (!again) break;
            say("back");
            prev = ease.from = nowMs(); ease.n = ease.calm = 0; ease.frame = ease.wait = 0;
        }
        waitScreen(seen);
        const double n = nowMs(), r0 = ran();
        const float dt = (float)std::min(100.0, n - prev) / 1000;
        prev = n;
        if (fast) { static bool there; if (!there) { there = g.h.now >= fast * 1000ll; g.speed = there ? 1 : 60; if (there) say("test: arrived at game second %lld", (long long)g.h.now / 1000); } }
        Input in = input();
        if (g.picture != picture) {                             // the chosen quality: how many lines, and samples a pixel
            static const int lines[4] = {720, 1080, 0, 0};
            picture = g.picture;
            shellLines(lines[picture & 3]);
            samples = picture == 3 ? 4 : 0;
            say("picture quality %d: %s lines, %d samples a pixel", picture, lines[picture & 3] ? std::to_string(lines[picture & 3]).c_str() : "all the", samples ? samples : 1);
        }
        if (!f.r.whole()) {                                     // what the first picture did not need
            f.r.load(3, err);
            if (f.r.whole()) say("everything there after %.1f s, memory %zu MB, %zu MB left, gl error %x: %s", (nowMs() - t0) / 1000, memUsed(), memLeft(), glGetError(), f.r.story().c_str());
        }
        const double f0 = nowMs(), w0 = f.r.spent[7];
        glBindFramebuffer(GL_FRAMEBUFFER, glScreen);
        f.frame(in, W, H, dt);
        if (f.leave) break;
        drawing += nowMs() - f0 - (f.r.spent[7] - w0);
        show();
        const double work = ran() - r0, whole = nowMs() - n;
        if (fault && n - t0 > 25000) { if (fault == 1) *(volatile int *)16 = 1; else for (;;) usleep(100000); }       // to see whether the log tells about it
        beat++; frames++; sum += work; worst = std::max(worst, whole); waited += std::max(0., whole - work);
        if (work > 40) heavy++; else if (heavy) heavy--;
        if (heavy > 60 && f.r.dustMost > 2000) { f.r.dustMost = 2000; heavy = 0; say("too much work for a picture, now with fewer particles"); }
        ease.n++; ease.frame += whole; ease.wait += std::max(0., whole - work);
        if (n - ease.from > 500 && ease.n > 3) {
            const double frame = ease.frame / ease.n, wait = ease.wait / ease.n;
            int to = f.r.step;
            if (frame > 28 && wait > frame * .35) to += frame > 50 ? 2 : 1;                  // the chip is what everybody waits for
            ease.calm = frame < 20 ? ease.calm + (int)(n - ease.from) : 0;
            if (to == f.r.step && to > f.r.best && ease.calm > ease.patience) { to--; ease.up = n; ease.calm = 0; }
            to = std::min(to, (int)Render::STEPS);
            if (to != f.r.step) {
                if (to > f.r.step) { ease.calm = 0; if (ease.up && n - ease.up < 15000) ease.patience = std::min(120000., ease.patience * 2); }     // the last step back was too early
                say("%.0f ms a picture, %.1f ms waiting: now step %d, %s", frame, wait, to, f.r.ease(to));
            }
            ease.from = n; ease.n = 0; ease.frame = ease.wait = 0;
        }
        if (n - noted > 15000) {
            auto &p = f.r.spent;
            const double k = 1. / frames;
            say("%.0f frames per second, slowest %.0f ms, step %d; processor %.1f ms: bones %.1f, shadows %.1f, ground %.1f, units %.1f, particles %.1f (late %.1f), interface %.1f; waiting %.1f ms, %.1f of them for the window; %d units, %d triangles and %d for shadows, %d particles; %d sounds, %d left out, slowest mix %.1f ms, %d gaps; game second %lld, %d ms late; memory %zu MB, %zu MB left; heat %d; gl error %x",
                frames * 1000.0 / (n - noted), worst, f.r.step, sum * k, p[0] * k, p[5] * k, p[2] * k, p[3] * k, p[6] * k, p[1] * k, drawing * k, waited * k, (p[4] + f.r.small.took) * k, f.r.drawn, f.r.triangles, f.r.cast, f.r.specks, (int)g.sound.started, (int)g.sound.dropped, g.sound.slowest.exchange(0) / 1000., shellSoundGaps(), (long long)g.h.now / 1000, (int)g.behind, memUsed(), memLeft(), shellHeat(), glGetError());
            noted = n; frames = 0; sum = worst = waited = drawing = 0;
            f.r.small.took = 0;
            for (double &q : f.r.spent) q = 0;
        }
    }
    say("leaving");
    end(true);
}

extern "C" void tavernStart(const char *documents, const char *app, const char *args, const char *about) {
    if (sys.running) return;
    sys.running = true;
    born = nowMs();
    dir = documents; bundle = app;
    const std::string file = dir + "/log.txt";
    static char t[12001];
    if (FILE *f = fopen(file.c_str(), "rb")) {                  // a log that tells of a crash is kept until the next crash
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, std::max(0l, n - 12000), SEEK_SET);
        t[fread(t, 1, 12000, f)] = 0;
        fclose(f);
        rename(file.c_str(), (dir + (strstr(t, "CRASH") || strstr(t, "STUCK") ? "/log_crash.txt" : "/log_before.txt")).c_str());
    }
    if ((logFile = fopen(file.c_str(), "w"))) logFd = fileno(logFile);
    alarms();
    say("tavern " __DATE__ " " __TIME__ ", %s, folder %s", about, dir.c_str());
    for (const char *n : {"tavern.pak", "tavern.rules", "brain.net"}) {
        struct stat a = {}, b = {};
        const bool inApp = !stat((bundle + "/" + n).c_str(), &a), here = !stat((dir + "/" + n).c_str(), &b);
        say("%s: %lld bytes in the app%s", n, inApp ? (long long)a.st_size : 0ll, here ? ", but the one in Documents goes first" : "");
    }
    openData = data;
    static Worker main;
    static std::string a = args ? args : "";
    main.start([] { play(a); }, 0, 0x800000);
}
