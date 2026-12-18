// The Android build: window, sound output, touch and pad, log file. android/java has the other half, which talks to the system.
// The pack, the rules and the trained numbers lie uncompressed inside the .apk and are read from there; a file of the same name in the app's own folder goes first.
#include "game.h"
#include <EGL/egl.h>
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <exception>
#include <jni.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <unwind.h>

// ---------------------------------------------------------------- log
static FILE *logFile;
static int logFd = -1;
static std::mutex logLock;
static double born;
static std::string dir;                                          // the app's own folder, which a PC can see over the cable
static void say(const char *f, ...) {
    char t[2048];
    va_list a;
    va_start(a, f);
    vsnprintf(t, sizeof t, f, a);
    va_end(a);
    std::lock_guard<std::mutex> l(logLock);
    if (logFile) { fprintf(logFile, "%8.2f  %s\n", (nowMs() - born) / 1000, t); fflush(logFile); }
    __android_log_write(ANDROID_LOG_INFO, "tavern", t);
}
static size_t memUsed() {                                        // MB that belong to this program alone
    long all = 0, here = 0, shared = 0;
    if (FILE *f = fopen("/proc/self/statm", "r")) { if (fscanf(f, "%ld %ld %ld", &all, &here, &shared) != 3) here = shared = 0; fclose(f); }
    return (size_t)(here - shared) * sysconf(_SC_PAGESIZE) >> 20;
}

// ---------------------------------------------------------------- what is written when something goes wrong
static pid_t crew[2];                                            // picture, game
static const char *crewName[] = {"picture", "game"};
struct Trail { uintptr_t pc[48]; int n = 0; };
static _Unwind_Reason_Code step(_Unwind_Context *c, void *p) { auto &t = *(Trail *)p; if (t.n < 48) if (uintptr_t a = _Unwind_GetIP(c)) t.pc[t.n++] = a; return t.n < 48 ? _URC_NO_REASON : _URC_END_OF_STACK; }
static void trail(const char *what) {                             // takes no memory of its own: that may be what is damaged
    static char o[6000];
    Trail t;
    _Unwind_Backtrace(step, &t);
    size_t n = snprintf(o, sizeof o, "%5d.00  %s\n  ", (int)((nowMs() - born) / 1000), what);
    for (int i = 0; i < t.n && n + 200 < sizeof o; i++) {
        Dl_info d = {};
        const bool known = dladdr((void *)t.pc[i], &d) && d.dli_fname;
        const char *lib = known ? strrchr(d.dli_fname, '/') : nullptr;
        n += snprintf(o + n, sizeof o - n, " %s+%llx", !known ? "?" : strstr(d.dli_fname, "libtavern") ? "" : lib ? lib + 1 : d.dli_fname, (unsigned long long)(t.pc[i] - (known ? (uintptr_t)d.dli_fbase : 0)));
    }
    n += snprintf(o + n, sizeof o - n, "\n");
    if (logFd >= 0) { write(logFd, o, n); fsync(logFd); }
    __android_log_write(ANDROID_LOG_ERROR, "tavern", o);
}
static struct sigaction before[64];
static void fell(int sig, siginfo_t *i, void *c) {
    static std::atomic<int> times{0};
    if (!times++) {
        char t[160];
        const pid_t me = gettid();
        snprintf(t, sizeof t, "CRASH in the %s thread: %s, address %llx", me == crew[0] ? crewName[0] : me == crew[1] ? crewName[1] : "other", strsignal(sig), (unsigned long long)(uintptr_t)i->si_addr);
        trail(t);
    }
    sigaction(sig, &before[sig], nullptr);                       // and now the system's own report
    if (i->si_code <= 0) raise(sig);
}
static void stands(int, siginfo_t *, void *) { const int e = errno; trail("  it is at"); errno = e; }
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

// ---------------------------------------------------------------- files inside the .apk
struct Piece { int fd = -1; off64_t from = 0, size = 0, at = 0; };
static std::map<std::string, Piece> inside;
static FILE *piece(const char *path) {
    if (FILE *f = fopen(path, "rb")) return f;
    const char *n = strrchr(path, '/');
    auto i = inside.find(n ? n + 1 : path);
    if (i == inside.end()) return nullptr;
    return funopen(new Piece(i->second),
        [](void *p, char *to, int n) -> int {
            auto &q = *(Piece *)p;
            ssize_t k = pread64(q.fd, to, (size_t)std::max<off64_t>(0, std::min<off64_t>(n, q.size - q.at)), q.from + q.at);
            if (k > 0) q.at += k;
            return (int)k;
        }, nullptr,
        [](void *p, fpos_t to, int how) -> fpos_t { auto &q = *(Piece *)p; off64_t t = (off64_t)to + (how == SEEK_CUR ? q.at : how == SEEK_END ? q.size : 0); if (t < 0) return -1; return (fpos_t)(q.at = t); },
        [](void *p) -> int { delete (Piece *)p; return 0; });
}

// ---------------------------------------------------------------- what the system's thread tells the game
static JavaVM *vm;
static jclass page;                                              // the Java half
struct Finger { int id; float x, y; bool seen, gone; };
static struct {
    std::mutex m;
    std::condition_variable cv;
    ANativeWindow *want = nullptr, *have = nullptr;              // the window there is, the one drawn into
    int wide = 0, high = 0, turn = 0, turnHave = 0;              // its size; counts the changes
    bool away = false, over = false, running = false;
    std::vector<Finger> fingers;
    bool taken = false, back = false;
    int pad = 0, hit = 0;                                        // held now; pushed since the last picture, even if let go already
    float axis[8] = {};                                          // both sticks, the cross, both triggers
    std::vector<int> keys;
} sys;
static std::atomic<bool> asleep{false}, silent{false};           // nobody is looking: no sound, no time
static void tell(const char *method, const char *a = nullptr, const char *b = nullptr) {
    JNIEnv *e = nullptr;
    if (!vm || vm->AttachCurrentThread(&e, nullptr)) return;
    if (a) { jstring x = e->NewStringUTF(a), y = e->NewStringUTF(b); e->CallStaticVoidMethod(page, e->GetStaticMethodID(page, method, "(Ljava/lang/String;Ljava/lang/String;)V"), x, y); }
    else e->CallStaticVoidMethod(page, e->GetStaticMethodID(page, method, "()V"));
    if (e->ExceptionCheck()) e->ExceptionClear();
    vm->DetachCurrentThread();
}

// ---------------------------------------------------------------- display
static EGLDisplay dpy;
static EGLSurface surf = EGL_NO_SURFACE, spare = EGL_NO_SURFACE;
static EGLContext ctx = EGL_NO_CONTEXT;
static EGLConfig cfg;
static int W = 1280, H = 720, most = 1080;                       // the picture; a screen with more lines gets it stretched
static bool display() {
    dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!dpy || !eglInitialize(dpy, nullptr, nullptr)) { say("display not available: %x", eglGetError()); return false; }
    EGLConfig all[64];
    EGLint n = 0;
    for (EGLint kind : {0x40 /* ES 3 */, EGL_OPENGL_ES2_BIT}) for (EGLint deep : {24, 16}) {     // some old systems have ES 3 and do not say so here
        const EGLint want[] = {EGL_RENDERABLE_TYPE, kind, EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, deep, EGL_STENCIL_SIZE, 8, EGL_NONE};
        if (n || (eglChooseConfig(dpy, want, all, 64, &n) && n)) break;
    }
    if (!n) { say("no picture format: %x", eglGetError()); return false; }
    int best = -1;
    for (int i = 0; i < n; i++) {                                // without transparency and without several samples, if there is one
        EGLint r = 0, a = 0, s = 0, d = 0;
        eglGetConfigAttrib(dpy, all[i], EGL_RED_SIZE, &r); eglGetConfigAttrib(dpy, all[i], EGL_ALPHA_SIZE, &a); eglGetConfigAttrib(dpy, all[i], EGL_SAMPLES, &s); eglGetConfigAttrib(dpy, all[i], EGL_DEPTH_SIZE, &d);
        const int q = (r == 8) * 8 + (s == 0) * 4 + (a == 0) * 2 + (d == 24);
        if (q > best) { best = q; cfg = all[i]; }
    }
    const EGLint at[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}, small[] = {EGL_WIDTH, 8, EGL_HEIGHT, 8, EGL_NONE};
    ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, at);
    spare = eglCreatePbufferSurface(dpy, cfg, small);            // something to stand on while there is no window
    if (!ctx || !spare || !eglMakeCurrent(dpy, spare, spare, ctx)) { say("no graphics context: %x", eglGetError()); return false; }
    say("graphics: %s, %s, %s", (const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    const char *ext = (const char *)glGetString(GL_EXTENSIONS), *v = (const char *)glGetString(GL_VERSION);
    if (!v || strncmp(v, "OpenGL ES ", 10) || atoi(v + 10) < 3) { say("OpenGL ES 3 is not there"); return false; }
    if (!ext || (!strstr(ext, "texture_compression_astc_ldr") && !strstr(ext, "texture_compression_astc"))) { say("pictures in ASTC are not among its extensions"); return false; }
    return true;
}
// Is there a window to draw into? Gives back the one the system wants back, takes a new one. wait: sleeps as long as there is none.
static bool window(bool wait) {
    std::unique_lock<std::mutex> l(sys.m);
    for (;;) {
        if (sys.have && (sys.have != sys.want || sys.turn != sys.turnHave)) {
            eglMakeCurrent(dpy, spare, spare, ctx);
            eglDestroySurface(dpy, surf);
            surf = EGL_NO_SURFACE;
            ANativeWindow_release(sys.have);
            sys.have = nullptr;
            sys.cv.notify_all();
        }
        if (sys.over) return false;
        if (sys.want && !sys.have && sys.wide > 0 && sys.high > 0) {
            H = std::min(sys.high, most); W = (int)((int64_t)sys.wide * H / sys.high) & ~1;
            ANativeWindow_setBuffersGeometry(sys.want, W, H, WINDOW_FORMAT_RGBX_8888);
            surf = eglCreateWindowSurface(dpy, cfg, sys.want, nullptr);
            if (surf && eglMakeCurrent(dpy, surf, surf, ctx)) {
                sys.have = sys.want; sys.turnHave = sys.turn;
                ANativeWindow_acquire(sys.have);
                eglSwapInterval(dpy, 1);
                say("window %dx%d, picture %dx%d", sys.wide, sys.high, W, H);
            } else {
                say("no window: %x", eglGetError());
                if (surf) eglDestroySurface(dpy, surf);
                surf = EGL_NO_SURFACE;
                eglMakeCurrent(dpy, spare, spare, ctx);
                if (wait) sys.cv.wait_for(l, std::chrono::milliseconds(200));
            }
        }
        if (sys.have && !sys.away) return true;
        if (!wait) return false;
        sys.cv.wait_for(l, std::chrono::milliseconds(500));
    }
}
static bool show() {                                             // false: the chip has lost everything it was given
    if (surf == EGL_NO_SURFACE) return true;
    if (eglSwapBuffers(dpy, surf)) return true;
    const EGLint e = eglGetError();
    if (e != EGL_CONTEXT_LOST) { static int said; if (said++ < 5) say("picture not shown: %x", e); return true; }
    say("graphics context lost");
    return false;
}

// ---------------------------------------------------------------- sound
static void speaker(Sound *s) {
    setpriority(PRIO_PROCESS, gettid(), -16);
    AAudioStream *o = nullptr;
    std::vector<int16_t> b;
    int part = 480, failed = 0;
    auto shut = [&] { if (o) { AAudioStream_requestStop(o); AAudioStream_close(o); o = nullptr; } };
    while (!silent) {
        if (asleep) { shut(); usleep(30000); continue; }
        if (!o) {                                                // at the start, and after headphones came or went
            AAudioStreamBuilder *q = nullptr;
            AAudio_createStreamBuilder(&q);
            AAudioStreamBuilder_setFormat(q, AAUDIO_FORMAT_PCM_I16); AAudioStreamBuilder_setChannelCount(q, 2); AAudioStreamBuilder_setSampleRate(q, 48000);
            aaudio_result_t r = AAudioStreamBuilder_openStream(q, &o);
            AAudioStreamBuilder_delete(q);
            if (r != AAUDIO_OK) { o = nullptr; if (failed++ < 3) say("no sound output: %s", AAudio_convertResultToText(r)); usleep(1000000); continue; }
            part = std::min(1024, std::max(192, AAudioStream_getFramesPerBurst(o)));
            AAudioStream_setBufferSizeInFrames(o, std::max(part * 2, 2400));       // 50 ms
            say("sound: %d a second, %d at a time, buffer %d of %d", AAudioStream_getSampleRate(o), part, AAudioStream_getBufferSizeInFrames(o), AAudioStream_getBufferCapacityInFrames(o));
            b.resize(part * 2);
            AAudioStream_requestStart(o);
        }
        s->mix(b.data(), part);
        if (AAudioStream_write(o, b.data(), part, 400000000) < 0) shut();
    }
    shut();
}

// ---------------------------------------------------------------- the game
static std::atomic<uint32_t> beat{0};                            // pictures shown
static std::atomic<int> phase{0};                                // 0 loading, 1 playing, 2 leaving
static Game *game;
static void watch() {                                            // looks whether picture and game still move; if one stands still, its place goes into the log
    uint32_t wasBeat = 0; int64_t wasNow = -1;
    int still[2] = {}, told[2] = {}, going = 0;
    while (!silent) {
        usleep(500000);
        if (phase == 2) { if (++going == 16) { say("did not stop in time"); _exit(0); } continue; }
        if (phase != 1 || asleep || game->renewing) { still[0] = still[1] = 0; continue; }
        uint32_t b = beat; int64_t n = *(volatile decltype(game->h.now) *)&game->h.now;
        still[0] = b == wasBeat ? still[0] + 1 : 0; still[1] = n == wasNow ? still[1] + 1 : 0;
        wasBeat = b; wasNow = n;
        for (int i = 0; i < 2; i++) if ((still[i] == 12 || still[i] == 60) && told[i]++ < 5 && crew[i]) {
            say("STUCK: the %s thread has not moved for %d seconds", crewName[i], still[i] / 2);
            syscall(SYS_tgkill, getpid(), crew[i], SIGUSR2);
        }
    }
}
static void sorry(const char *title, const std::string &text) { say("stopped: %s: %s", title, text.c_str()); tell("sorry", title, text.c_str()); }
static double ran() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }     // ms this thread has really been at work
static Input input(double n) {
    Input in;
    std::lock_guard<std::mutex> l(sys.m);
    const float k = sys.high > 0 ? (float)H / sys.high : 1;
    for (auto &f : sys.fingers) { in.touch.push_back({f.id, f.x * k, f.y * k}); f.seen = true; }
    sys.fingers.erase(std::remove_if(sys.fingers.begin(), sys.fingers.end(), [](const Finger &f) { return f.gone; }), sys.fingers.end());       // even the shortest tap is there for one picture
    in.taken = sys.taken; in.back = sys.back; in.keys.swap(sys.keys);
    sys.taken = sys.back = false;
    in.pad = sys.pad | sys.hit; sys.hit = 0;
    const float *a = sys.axis;
    auto axis = [](float q) { return fabsf(q) < .16f ? 0.f : (q - (q > 0 ? .16f : -.16f)) / .84f; };
    in.lx = axis(a[0]); in.ly = -axis(a[1]); in.rx = axis(a[2]); in.ry = -axis(a[3]);
    if (a[4] < -.5f) in.pad |= Input::LEFT; if (a[4] > .5f) in.pad |= Input::RIGHT;
    if (a[5] < -.5f) in.pad |= Input::UP; if (a[5] > .5f) in.pad |= Input::DOWN;
    if (a[6] > .5f) in.pad |= Input::ZL; if (a[7] > .5f) in.pad |= Input::ZR;
    return in;
}
static void play(std::string args) {
    crew[0] = gettid();
    setpriority(PRIO_PROCESS, crew[0], -8);
    static Game g;
    static Front f(g);
    game = &g;
    auto option = [&](const char *name) { size_t p = args.find(name); return p == std::string::npos ? 0 : atoi(args.c_str() + p + strlen(name)); };      // for tests: fast=<second to run ahead to> seed=<n> fault=<1 falls, 2 stands still>
    const int fast = option("fast="), seed = option("seed="), fault = option("fault=");
    if (int q = option("lines=")) most = q;
    Worker guard, loud;
    auto end = [&](bool leave) {
        phase = 2;
        g.stop();
        silent = true;
        f.pak.stop();
        f.r.crew.stop();
        loud.join(); guard.join();
        { std::lock_guard<std::mutex> l(sys.m); sys.over = true; }
        window(false);                                           // gives the window back
        say("ended");
        if (leave) tell("leave");
    };
    if (!display()) return sorry("无法启动", "这台手机的图形芯片不支持所需的功能（OpenGL ES 3.0 和 ASTC 贴图）。");
    FILE *q = openData((dir + "/tavern.pak").c_str());
    if (!q) return sorry("缺少游戏文件", "安装包里没有 tavern.pak。\n\n可以用数据线把 tavern.pak、tavern.rules 和 brain.net 复制到\n" + dir);
    fclose(q);
    for (const char *o : {"1=0001", "2=0001", "3=0002", "4=0002", "5=0001", "6=0001", "7=0001"}) g.h.options[std::string(o, 1)] = o + 2;
    for (int k = 1; k < 10; k++) {                                // a folder left behind by an earlier installation may not be ours, and the system does not let us touch it
        g.h.bankDir = dir + "/save" + (k > 1 ? std::to_string(k) : "");
        if (!mkdir(g.h.bankDir.c_str(), 0777) || !access(g.h.bankDir.c_str(), R_OK | W_OK | X_OK)) break;
        say("%s belongs to somebody else", g.h.bankDir.c_str());
    }
    g.h.seed = seed ? seed : (uint32_t)(time(nullptr) * 2654435761u ^ getpid()) | 1;
    g.autoCamera = true;
    g.note = [](const std::string &s) { if (gettid() != crew[0]) crew[1] = gettid(); say("%s", s.c_str()); };
    f.ui.padHelp = f.ui.phone = true;
    std::string err;
    double drew = 0;
    const double t0 = nowMs();
    auto loading = [&](float) {
        if (nowMs() - drew < 50) return;
        drew = nowMs();
        if (!window(false)) return;                              // goes on loading while nobody looks
        f.ui.loading(f.r.loaded() * .95f, "正在载入", W, H);
        show();
    };
    window(true);
    guard.start([] { watch(); });
    g.start(dir, "");                                            // the rules on a second core while this one fills the graphics memory
    f.r.later = true;
    if (!f.init(dir + "/tavern.pak", [](const char *n) { void *p = dlsym(RTLD_DEFAULT, n); return p ? p : (void *)eglGetProcAddress(n); }, err, loading)) { sorry("图形初始化失败", err); return end(false); }
    if (g.maker.looks.empty()) { sorry("游戏文件版本不对", "tavern.pak 与程序版本不一致。"); return end(false); }
    say("what there is known after %.1f s", (nowMs() - t0) / 1000);
    loud.start([] { speaker(&game->sound); });
    for (bool enough = false; !g.failed; loading(1)) {
        SceneP a, b;
        if (!enough && f.r.loaded() >= 1) { enough = true; say("enough for the first picture after %.1f s, memory %zu MB, gl error %x: %s", (nowMs() - t0) / 1000, memUsed(), glGetError(), f.r.story().c_str()); }
        if (enough && g.scenes(a, b) && a != b) break;
        if (!f.r.load(60, err)) { sorry("图形初始化失败", err); return end(false); }
        if (f.r.whole()) usleep(10000);
    }
    if (g.failed) { sorry("规则载入失败", "tavern.rules 无法使用：" + g.error); return end(false); }
    say("game running after %.1f s, memory %zu MB", (nowMs() - t0) / 1000, memUsed());
    f.pak.playing = true;
    double prev = nowMs(), noted = prev, sum = 0, worst = 0, waited = 0, drawing = 0;
    int frames = 0, heavy = 0;
    struct { double from, frame = 0, wait = 0, up = 0, patience = 6000; int n = 0, calm = 0; } ease;       // how easy the picture is made: looked at every half second, in both directions
    ease.from = prev;
    phase = 1;
    while (!f.leave) {
        if (!window(false)) {                                    // away: the match waits
            const float speed = g.speed;
            g.speed = 0; asleep = true;
            say("away, memory %zu MB", memUsed());
            const bool again = window(true);
            asleep = false; g.speed = speed;
            if (!again) break;
            say("back");
            prev = ease.from = nowMs(); ease.n = ease.calm = 0; ease.frame = ease.wait = 0;
        }
        const double n = nowMs(), r0 = ran();
        const float dt = (float)std::min(100.0, n - prev) / 1000;
        prev = n;
        if (fast) { static bool there; if (!there) { there = g.h.now >= fast * 1000ll; g.speed = there ? 1 : 60; if (there) say("test: arrived at game second %lld", (long long)g.h.now / 1000); } }
        Input in = input(n);
        if (!f.r.whole()) {                                      // what the first picture did not need
            f.r.load(3, err);
            if (f.r.whole()) say("everything there after %.1f s, memory %zu MB, gl error %x: %s", (nowMs() - t0) / 1000, memUsed(), glGetError(), f.r.story().c_str());
        }
        const double f0 = nowMs(), w0 = f.r.spent[7];
        f.frame(in, W, H, dt);
        if (f.leave) break;
        drawing += nowMs() - f0 - (f.r.spent[7] - w0);
        if (!show()) { sorry("画面中断", "系统收回了图形内存，请重新打开游戏。"); return end(false); }
        const double work = ran() - r0, left = 15.2 - (nowMs() - n);
        double whole = nowMs() - n;
        if (left > 0 && left < 15.2) usleep((useconds_t)(left * 1000));      // sixty pictures a second are enough, also on screens that can do more: the phone stays cool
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
            say("%.0f frames per second, slowest %.0f ms, step %d; processor %.1f ms: bones %.1f, shadows %.1f, ground %.1f, units %.1f, particles %.1f (late %.1f), interface %.1f; waiting %.1f ms, %.1f of them for the window; %d units, %d triangles and %d for shadows, %d particles; %d sounds, %d left out; game second %lld, %d ms late; memory %zu MB; gl error %x",
                frames * 1000.0 / (n - noted), worst, f.r.step, sum * k, p[0] * k, p[5] * k, p[2] * k, p[3] * k, p[6] * k, p[1] * k, drawing * k, waited * k, (p[4] + f.r.small.took) * k, f.r.drawn, f.r.triangles, f.r.cast, f.r.specks, (int)g.sound.started, (int)g.sound.dropped, (long long)g.h.now / 1000, (int)g.behind, memUsed(), glGetError());
            noted = n; frames = 0; sum = worst = waited = drawing = 0;
            f.r.small.took = 0;
            for (double &q : f.r.spent) q = 0;
        }
    }
    say("leaving");
    end(true);
}

// ---------------------------------------------------------------- called by the Java half
extern "C" {
#define NATIVE(type, name) JNIEXPORT type JNICALL Java_io_github_opentavern_Main_##name
NATIVE(void, start)(JNIEnv *e, jclass c, jstring folder, jstring args, jstring about, jobjectArray names, jintArray fds, jlongArray from, jlongArray size) {
    if (sys.running) return;                                     // the page was made anew, the game goes on
    sys.running = true;
    born = nowMs();
    e->GetJavaVM(&vm);
    page = (jclass)e->NewGlobalRef(c);
    auto str = [&](jstring s) { const char *p = e->GetStringUTFChars(s, nullptr); std::string o = p ? p : ""; e->ReleaseStringUTFChars(s, p); return o; };
    dir = str(folder);
    const std::string file = dir + "/log.txt";
    static char t[12001];
    if (FILE *f = fopen(file.c_str(), "rb")) {                  // a log that tells of a crash is kept until the next crash
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, std::max(0l, n - 12000), SEEK_SET);
        t[fread(t, 1, 12000, f)] = 0;
        fclose(f);
    }
    if (rename(file.c_str(), (dir + (strstr(t, "CRASH") || strstr(t, "STUCK") ? "/log_crash.txt" : "/log_before.txt")).c_str())) remove(file.c_str());
    if ((logFile = fopen(file.c_str(), "w"))) logFd = fileno(logFile);
    alarms();
    say("tavern " __DATE__ " " __TIME__ ", %s, folder %s", str(about).c_str(), dir.c_str());
    for (int i = 0; i < e->GetArrayLength(names); i++) {
        Piece p;
        jint fd; jlong a, b;
        e->GetIntArrayRegion(fds, i, 1, &fd); e->GetLongArrayRegion(from, i, 1, &a); e->GetLongArrayRegion(size, i, 1, &b);
        p.fd = fd; p.from = a; p.size = b;
        std::string n = str((jstring)e->GetObjectArrayElement(names, i));
        if (fd >= 0) inside[n] = p;
        struct stat st;
        say("%s: %lld bytes%s", n.c_str(), (long long)b, !stat((dir + "/" + n).c_str(), &st) ? ", but the one in the folder goes first" : "");
    }
    openData = piece;
    static Worker main;
    static std::string a = str(args);
    main.start([] { play(a); }, 0, 0x800000);
}
NATIVE(void, surface)(JNIEnv *e, jclass, jobject s, jint w, jint h) {
    ANativeWindow *n = s ? ANativeWindow_fromSurface(e, s) : nullptr, *old;
    std::unique_lock<std::mutex> l(sys.m);
    old = sys.want;
    if (n != old || w != sys.wide || h != sys.high) sys.turn++;
    sys.want = n; sys.wide = w; sys.high = h;
    sys.cv.notify_all();
    if (!n) sys.cv.wait_for(l, std::chrono::milliseconds(2000), [] { return !sys.have; });      // it must not be drawn into once this returns
    l.unlock();
    if (old) ANativeWindow_release(old);
}
NATIVE(void, away)(JNIEnv *, jclass, jboolean yes) { std::lock_guard<std::mutex> l(sys.m); sys.away = yes; sys.pad = sys.hit = 0; memset(sys.axis, 0, sizeof sys.axis); sys.cv.notify_all(); }
NATIVE(void, touch)(JNIEnv *, jclass, jint what, jint id, jfloat x, jfloat y) {      // 0 down, 1 moved, 2 up, 3 all of them taken away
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
NATIVE(jboolean, key)(JNIEnv *, jclass, jint k, jboolean down) {
    static const std::pair<int, int> pad[] = {{96, Input::A}, {97, Input::B}, {99, Input::X}, {100, Input::Y}, {102, Input::L}, {103, Input::R}, {104, Input::ZL}, {105, Input::ZR}, {106, Input::LS}, {107, Input::RS}, {108, Input::PLUS}, {109, Input::MINUS},
        {19, Input::UP}, {20, Input::DOWN}, {21, Input::LEFT}, {22, Input::RIGHT}, {23, Input::A}};
    std::lock_guard<std::mutex> l(sys.m);
    if (k == 4) { if (down) sys.back = true; return true; }
    for (auto &q : pad) if (q.first == k) { if (down) sys.pad |= q.second, sys.hit |= q.second; else sys.pad &= ~q.second; return true; }
    const int n = k >= 29 && k <= 54 ? 13 + k - 29 : k >= 7 && k <= 16 ? 3 + k - 7 : k == 62 ? 39 : k == 111 ? 66 : k == 66 ? 67 : k == 61 ? 69 : 0;      // a keyboard: the number the script knows the key by
    if (n && down) sys.keys.push_back(n);
    return n != 0;
}
NATIVE(void, axes)(JNIEnv *e, jclass, jfloatArray v) { std::lock_guard<std::mutex> l(sys.m); if (e->GetArrayLength(v) == 8) e->GetFloatArrayRegion(v, 0, 8, sys.axis); }
}
