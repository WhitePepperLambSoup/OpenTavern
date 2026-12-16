// The Switch build: display, sound output, pad and touch, log file.
// Everything lives next to the program: tavern.pak (pictures, models, sounds), tavern.rules (scripts and tables), save/, log.txt
#include "game.h"
#include <switch.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <png.h>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

// ---------------------------------------------------------------- log: every line is on the card before the next one is written
static FILE *logFile;
static int logFd = -1;                                           // the same file for the crash report, which must not wait for a lock
static Mutex logLock;
static double born;
static void say(const char *f, ...) {
    char t[2048];
    va_list a;
    va_start(a, f);
    vsnprintf(t, sizeof t, f, a);
    va_end(a);
    mutexLock(&logLock);
    if (logFile) { fprintf(logFile, "%8.2f  %s\n", (nowMs() - born) / 1000, t); fflush(logFile); fsync(fileno(logFile)); }
    printf("%s\n", t);
    mutexUnlock(&logLock);
}
// The loader hands the whole memory to the program at the start, so the system's own figure says nothing: what counts is how much of the heap is taken.
extern "C" char *fake_heap_start, *fake_heap_end;
size_t heapUsed();                                               // heap_nx.cpp
size_t heapPictures();
static size_t memUsed() { return heapUsed() >> 20; }
static size_t memHeap() { return (size_t)(fake_heap_end - fake_heap_start) >> 20; }
static size_t memAll() { u64 v = 0; svcGetInfo(&v, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0); return (size_t)(v >> 20); }

// ---------------------------------------------------------------- what is written when something goes wrong
// Addresses are offsets into tavern.elf: tools\crash.ps1 turns a log into functions and lines.
extern "C" char __start__ __attribute__((visibility("hidden")));       // hidden: otherwise the linker hands out plain 0
static Thread *crew[4];                                          // picture, game, sound, the one that helps the picture
static const char *crewName[] = {"picture", "game", "sound", "helper"};
static const char *threadName(Thread *t) { for (int i = 0; i < 4; i++) if (t && crew[i] == t) return crewName[i]; return "another"; }
static bool readable(u64 a, u64 *end) { MemoryInfo mi; u32 pi; if (R_FAILED(svcQueryMemory(&mi, &pi, a)) || !(mi.perm & Perm_R)) return false; *end = mi.addr + mi.size; return true; }
static size_t trail(char *o, size_t room, u64 pc, u64 lr, u64 fp, u64 sp) {       // takes no lock and no memory
    u64 base = (u64)&__start__, code = base, end = 0;
    readable(base, &code);
    size_t n = snprintf(o, room, "base %llx pc +%llx lr +%llx\n  callers:", (unsigned long long)base, (unsigned long long)(pc - base), (unsigned long long)(lr - base));
    for (int i = 0; i < 40 && fp > 0x1000 && !(fp & 7) && n + 40 < room; i++) {
        if (fp + 16 > end && !readable(fp, &end)) break;
        u64 *q = (u64 *)fp;
        n += snprintf(o + n, room - n, " +%llx", (unsigned long long)(q[1] - base));
        if (q[0] <= fp) break;
        fp = q[0];
    }
    n += snprintf(o + n, room - n, "\n  stack:");                // libraries keep no chain of callers: everything on the stack that follows a call
    sp &= ~7ull; end = 0;
    for (int i = 0, k = 0; i < 1500 && k < 40 && n + 40 < room; i++, sp += 8) {
        if (sp + 8 > end && !readable(sp, &end)) break;
        u64 v = *(u64 *)sp;
        if (v < base + 4 || v >= code || v & 3) continue;
        u32 c = *(u32 *)(v - 4);
        if ((c & 0xFC000000) == 0x94000000 || (c & 0xFFFFFC1F) == 0xD63F0000) { n += snprintf(o + n, room - n, " +%llx", (unsigned long long)(v - base)); k++; }
    }
    n += snprintf(o + n, room - n, "\n");
    return n;
}
static char report[6000];                                       // no broken numbers in here: printing those takes memory, and memory may be what is damaged
static void put(const char *t, size_t n) { if (logFd >= 0) { write(logFd, t, n); fsync(logFd); } svcOutputDebugString(t, n); }
extern "C" {
u32 __nx_nv_transfermem_size = 0x2000000;                       // the graphics service keeps its lists of textures here; its usual 8 MB are for small programs
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;
void __libnx_exception_handler(ThreadExceptionDump *c) {
    static std::atomic<int> times{0};
    if (times++) svcExitProcess();                              // a second one while writing about the first
    const char *what = c->error_desc == ThreadExceptionDesc_InstructionAbort ? "jump to a bad address" : c->error_desc == ThreadExceptionDesc_MisalignedPC ? "jump to an odd address" : c->error_desc == ThreadExceptionDesc_MisalignedSP ? "bad stack"
        : c->error_desc == ThreadExceptionDesc_Trap ? "forbidden instruction" : c->error_desc == ThreadExceptionDesc_SError ? "bus error" : "bad memory access";
    size_t n = snprintf(report, sizeof report, "%5d.00  CRASH in the %s thread: %s (%x), address %llx\n  ", (int)((nowMs() - born) / 1000), threadName(threadGetSelf()), what, (unsigned)c->error_desc, (unsigned long long)c->far.x);
    n += trail(report + n, sizeof report - n - 900, c->pc.x, c->lr.x, c->fp.x, c->sp.x);
    for (int i = 0; i < 29; i++) n += snprintf(report + n, sizeof report - n, "%sx%d=%llx", i % 8 ? " " : i ? "\n  " : "  ", i, (unsigned long long)c->cpu_gprs[i].x);
    n += snprintf(report + n, sizeof report - n, "\n  sp=%llx fp=%llx\n", (unsigned long long)c->sp.x, (unsigned long long)c->fp.x);
    put(report, n);
    svcExitProcess();
}
static void NX_NORETURN gaveUp(const char *why) {
    static std::atomic<int> times{0};
    if (!times++) {
        size_t n = snprintf(report, sizeof report, "%5d.00  CRASH in the %s thread: %s\n  ", (int)((nowMs() - born) / 1000), threadName(threadGetSelf()), why);
        u64 fp = (u64)__builtin_frame_address(0);
        n += trail(report + n, sizeof report - n, (u64)&gaveUp, (u64)__builtin_return_address(0), fp, fp);
        put(report, n);
        say("memory %zu of %zu MB", memUsed(), memHeap());
    }
    svcExitProcess();
    __builtin_unreachable();
}
void NX_NORETURN abort() { gaveUp("abort"); }                     // the graphics driver and the language's own checks end here
void NX_NORETURN diagAbortWithResult(Result r) { char t[64]; snprintf(t, sizeof t, "system call failed: %04d-%04d", 2000 + R_MODULE(r), R_DESCRIPTION(r)); gaveUp(t); }
}
static const float PACK_SHARE = .9f;                             // how much of the pack is read while loading
static std::atomic<uint32_t> beat{0};                            // pictures shown
static std::atomic<int> phase{0};                                // 0 loading, 1 playing, 2 leaving
static std::atomic<bool> silent{false};
// Looks twice a second whether picture and game still move; if one stands still, its place goes into the log. Time spent in the HOME menu does not count: this thread sleeps as well then.
static void watch(Game *g) {
    uint32_t wasBeat = 0; int64_t wasNow = -1;
    int still[2] = {}, told[2] = {}, going = 0;
    for (int tick = 1; !silent; tick++) {
        svcSleepThread(500000000);
        if (phase == 2) { if (++going == 16) { say("did not stop in time"); svcExitProcess(); } continue; }
        if (phase != 1) continue;
        if (g->renewing) { still[0] = still[1] = 0; continue; }
        uint32_t b = beat; int64_t n = *(volatile decltype(g->h.now) *)&g->h.now;
        still[0] = b == wasBeat ? still[0] + 1 : 0; still[1] = n == wasNow ? still[1] + 1 : 0;
        wasBeat = b; wasNow = n;
        for (int i = 0; i < 2; i++) {
            if ((still[i] != 12 && still[i] != 60) || told[i]++ > 5 || !crew[i]) continue;
            static char t[5000];
            ThreadContext c;
            size_t k = 0;
            if (R_SUCCEEDED(threadPause(crew[i]))) {             // no lock may be taken while it is held
                if (R_SUCCEEDED(threadDumpContext(&c, crew[i]))) k = trail(t, sizeof t, c.pc.x, c.lr, c.fp, c.sp);
                threadResume(crew[i]);
            }
            say("STUCK: the %s thread has not moved for %d seconds\n  %.*s", crewName[i], still[i] / 2, (int)k, t);
        }
    }
}

// Started from the album there is no memory for the game, and the console's error dialog would itself break down: it is only for full applications.
#include "notice.inc"
static void notice() {
    png_image im = {};
    im.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&im, NOTICE, sizeof NOTICE)) return;
    im.format = PNG_FORMAT_RGBA;
    std::vector<uint8_t> px(PNG_IMAGE_SIZE(im));
    Framebuffer fb;
    if (!png_image_finish_read(&im, nullptr, px.data(), 0, nullptr) || R_FAILED(framebufferCreate(&fb, nwindowGetDefault(), im.width, im.height, PIXEL_FORMAT_RGBA_8888, 2)) || R_FAILED(framebufferMakeLinear(&fb))) return;
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
    HidTouchScreenState t = {};
    for (int i = 0; i < 3600 && appletMainLoop(); i++) {         // at most a minute
        padUpdate(&pad);
        hidGetTouchScreenStates(&t, 1);
        if (i > 30 && (padGetButtonsDown(&pad) || t.count)) break;
        u32 step;
        uint8_t *o = (uint8_t *)framebufferBegin(&fb, &step);
        for (u32 y = 0; y < im.height; y++) memcpy(o + y * step, &px[y * im.width * 4], im.width * 4);
        framebufferEnd(&fb);
        svcSleepThread(16000000);
    }
    framebufferClose(&fb);
}
static void sorry(const char *shortText, const char *longText) {
    say("stopped: %s", longText);
    ErrorApplicationConfig c;
    if (R_SUCCEEDED(errorApplicationCreate(&c, shortText, longText))) errorApplicationShow(&c);
}

// ---------------------------------------------------------------- display
static EGLDisplay dpy;
static EGLSurface surf;
static EGLContext ctx;
static bool display(int W, int H) {
    NWindow *win = nwindowGetDefault();
    nwindowSetDimensions(win, W, H);
    dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!dpy || !eglInitialize(dpy, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API)) { say("display not available: %x", eglGetError()); return false; }
    static const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE};
    EGLConfig cfg;
    EGLint n = 0;
    if (!eglChooseConfig(dpy, want, &cfg, 1, &n) || !n) { say("no picture format: %x", eglGetError()); return false; }
    if (!(surf = eglCreateWindowSurface(dpy, cfg, win, nullptr))) { say("no window: %x", eglGetError()); return false; }
    for (int minor : {3, 0}) {                                  // 4.3, or at least 3.3
        EGLint at[] = {EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR, EGL_CONTEXT_MAJOR_VERSION_KHR, minor ? 4 : 3, EGL_CONTEXT_MINOR_VERSION_KHR, 3, EGL_NONE};
        if ((ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, at))) break;
    }
    if (!ctx || !eglMakeCurrent(dpy, surf, surf, ctx)) { say("no graphics context: %x", eglGetError()); return false; }
    std::string e;
    if (!glStart([](const char *n) { return (void *)eglGetProcAddress(n); }, e)) { say("%s", e.c_str()); return false; }
    say("graphics: %s, %s", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    return true;
}

// ---------------------------------------------------------------- sound
static void speaker(Sound *s) {
    crew[2] = threadGetSelf();
    const int frames = 1024, count = 4;
    if (R_FAILED(audoutInitialize()) || R_FAILED(audoutStartAudioOut())) { say("no sound output"); return; }
    int16_t *mem = (int16_t *)memalign(0x1000, count * 0x1000);
    static AudioOutBuffer b[count];
    for (int i = 0; i < count; i++) {
        b[i].next = nullptr; b[i].buffer = (u8 *)mem + i * 0x1000; b[i].buffer_size = 0x1000; b[i].data_size = frames * 4; b[i].data_offset = 0;
        s->mix((int16_t *)b[i].buffer, frames);
        armDCacheFlush(b[i].buffer, frames * 4);
        audoutAppendAudioOutBuffer(&b[i]);
    }
    while (!silent) {
        AudioOutBuffer *done = nullptr;
        u32 n = 0;
        if (R_FAILED(audoutWaitPlayFinish(&done, &n, 200000000ull)) || !done) continue;
        s->mix((int16_t *)done->buffer, frames);
        armDCacheFlush(done->buffer, frames * 4);
        audoutAppendAudioOutBuffer(done);
    }
    audoutStopAudioOut();
    audoutExit();
}

// Asked to close: the system says so once, and everything that waits has to hear it.
static bool alive() { static bool over = false; if (!over && !appletMainLoop()) { over = true; say("the system asks to close"); } return !over; }
static void NX_NORETURN finish() {
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    if (ctx) { eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); eglDestroyContext(dpy, ctx); }
    if (surf) eglDestroySurface(dpy, surf);
    if (dpy) eglTerminate(dpy);
    say("ended");
    logFd = -1;
    if (logFile) fclose(logFile);
    logFile = nullptr;
    _Exit(0);                                                   // no long clean-up of a hundred thousand objects
}
// For trying out the reports above: "tavern.nro fault=picture". The menu on the console starts programs without arguments.
static void fault(const std::string &what, Game &g, Front &f) {
    static bool done = false;
    static int count = 0;
    if (what.compare(0, 5, "fast=") == 0) {                       // runs ahead to that game second, then goes on as usual
        long long to = atoi(what.c_str() + 5) * 1000ll, at = g.h.now;
        if (!done && at >= to) { done = true; g.speed = 1; say("test: arrived at game second %lld", at / 1000); } else if (!done) g.speed = 60;
        return;
    }
    if (what == "fault=lighter") { if (++count % 1500 == 0) if (const char *w = f.r.lighter()) say("now with %s, gl error %x", w, glGetError()); return; }
    if (done) return;
    done = true;
    say("test: %s", what.c_str());
    if (what == "fault=picture") *(volatile int *)0x10 = 1;
    if (what == "fault=game") g.post([](Host &) { *(volatile int *)0x20 = 1; });
    if (what == "fault=heap") g.post([](Host &) { std::vector<void *> v; for (int i = 0; i < 200; i++) v.push_back(malloc(700)); for (void *p : v) memset((char *)p - 16, 0x55, 900); for (void *p : v) free(p); });
    if (what == "fault=throw") g.post([](Host &) { throw std::runtime_error("on purpose"); });
    if (what == "fault=abort") abort();
    if (what == "fault=stuck") g.post([](Host &) { svcSleepThread(20000000000ll); });
}
// Is the file whole? A copy that was broken off is found here and not by a crash later.
static std::string damage(const std::string &file, long long size, bool pack) {
    long long want = 0;
    if (pack) {
        Pak p;
        if (p.open(file)) { for (auto &e : p.f) want = std::max(want, (long long)(e.second.first + e.second.second)); }
        if (p.fp) fclose(p.fp);
        if (want && size >= want) return "";
    } else if (FILE *f = fopen(file.c_str(), "rb")) {
        char a[8] = "", b[3] = "";
        fread(a, 1, 8, f); fseek(f, -3, SEEK_END); fread(b, 1, 3, f); fclose(f);
        if (!memcmp(a + 4, "TVR1", 4) && !memcmp(b, "END", 3)) return "";
    }
    return want > size ? "文件没有复制完整：应有 " + std::to_string(want >> 20) + " MB，实际 " + std::to_string(size >> 20) + " MB。\n\n请重新复制。" : "文件已损坏或版本不对，请重新复制整个 tavern 文件夹。";
}

int main(int argc, char **argv) {
    born = nowMs();
    mutexInit(&logLock);
    std::string dir = "sdmc:/switch/tavern";
    if (argc > 0 && argv[0]) { std::string a = argv[0]; size_t q = a.rfind('/'); if (q != std::string::npos && a.find(":/") != std::string::npos) dir = a.substr(0, q); }
    bool crashed = false, ended = true;
    if (FILE *f = fopen((dir + "/log.txt").c_str(), "rb")) {    // a log that tells of a crash is kept until the next crash
        static char t[12001];
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, std::max(0l, n - 12000), SEEK_SET);
        t[fread(t, 1, 12000, f)] = 0;
        fclose(f);
        ended = strstr(t, "  ended") != nullptr;
        crashed = strstr(t, "CRASH") || strstr(t, "STUCK");
        std::string to = dir + (crashed ? "/log_crash.txt" : "/log_before.txt");
        remove(to.c_str());                                     // the card's file system does not replace a file by renaming
        rename((dir + "/log.txt").c_str(), to.c_str());
    }
    if ((logFile = fopen((dir + "/log.txt").c_str(), "w"))) logFd = fileno(logFile);
    std::set_terminate([] {
        static char t[300] = "unhandled error";
        try { if (auto e = std::current_exception()) std::rethrow_exception(e); } catch (const std::exception &x) { snprintf(t, sizeof t, "unhandled error: %s", x.what()); } catch (...) {}
        gaveUp(t);
    });
    crew[0] = threadGetSelf();
    u32 v = hosversionGet();
    say("tavern " __DATE__ " " __TIME__ ", system %u.%u.%u, folder %s, heap %zu MB of %zu MB, applet type %d", HOSVER_MAJOR(v), HOSVER_MINOR(v), HOSVER_MICRO(v), dir.c_str(), memHeap(), memAll(), (int)appletGetAppletType());
    if (crashed || !ended) say(crashed ? "the last run crashed, its log is now log_crash.txt" : "the last run did not end by itself, its log is now log_before.txt");
    if (appletGetAppletType() != AppletType_Application && appletGetAppletType() != AppletType_SystemApplication || memAll() < 1200 || memHeap() < 1000) {
        say("stopped: not enough memory here, has to be started over a game");
        notice();
        finish();
    }
    long long packSize = 0;
    for (const char *f : {"/tavern.pak", "/tavern.rules"}) {
        struct stat st;
        if (stat((dir + f).c_str(), &st)) { sorry("缺少游戏文件", ("找不到 " + dir + f + "\n\n请把整个 tavern 文件夹复制到存储卡的 switch 文件夹里。").c_str()); finish(); }
        std::string e = damage(dir + f, st.st_size, f[8] == 'p');
        say("%s: %lld bytes%s", f, (long long)st.st_size, e.empty() ? "" : ", damaged");
        if (!e.empty()) { sorry("游戏文件有问题", (dir + f + "\n\n" + e).c_str()); finish(); }
        if (f[8] == 'p') packSize = st.st_size;
    }
    mkdir((dir + "/save").c_str(), 0777);
    appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad);
    const int W = 1280, H = 720;
    if (!display(W, H)) { sorry("图形初始化失败", "请保留 switch/tavern/log.txt 以便查找原因。"); finish(); }
    static AppletHookCookie hook;
    appletHook(&hook, [](AppletHookType t, void *) {
        if (t == AppletHookType_OnFocusState) say("focus %d", (int)appletGetFocusState());
        if (t == AppletHookType_OnOperationMode) say(appletGetOperationMode() == AppletOperationMode_Console ? "on the television" : "in the hands");      // the picture stays 1280x720, the system stretches it
        if (t == AppletHookType_OnResume) say("woken up");
    }, nullptr);
    eglSwapInterval(dpy, 1);

    static Game g;
    static Front f(g);
    for (const char *o : {"1=0001", "2=0001", "3=0002", "4=0002", "5=0001", "6=0001", "7=0001"}) g.h.options[std::string(o, 1)] = o + 2;
    g.h.bankDir = dir + "/save";
    { u64 t = armGetSystemTick(); g.h.seed = (uint32_t)(t ^ t >> 17) | 1; }
    if (argc > 1) if (const char *q = strchr(argv[1], ':')) g.h.seed = atoi(q + 1);      // test: always the same match
    g.autoCamera = true;
    g.note = [](const std::string &s) { if (threadGetSelf() != crew[0]) crew[1] = threadGetSelf(); say("%s", s.c_str()); };
    f.ui.padHelp = true;
    std::string err;
    double drew = 0, t0 = nowMs();
    Worker guard, loud;
    auto end = [&] {                                            // every thread has to be gone before the loader takes the program out of memory
        say("leaving");
        phase = 2;
        g.stop();
        silent = true;
        f.r.crew.stop();
        loud.join();
        guard.join();
        finish();
    };
    auto loading = [&](float) {
        if (nowMs() - drew < 100) return;
        drew = nowMs();
        if (!alive()) end();
        f.ui.loading(f.pak.got / (packSize * PACK_SHARE), "正在载入", W, H);
        eglSwapBuffers(dpy, surf);
    };
    guard.start([] { watch(&g); }, 2, 0x10000);
    g.start(dir, "");                                           // rules on the second core while this one fills the graphics memory
    if (!f.init(dir + "/tavern.pak", [](const char *n) { return (void *)eglGetProcAddress(n); }, err, loading)) {
        sorry("图形初始化失败", err.c_str());
        end();
    }
    if (g.maker.looks.empty()) { sorry("游戏文件版本不对", "tavern.pak 与程序版本不一致，请重新复制整个 tavern 文件夹。"); end(); }
    { double q = (nowMs() - t0) / 1000; say("pictures ready after %.1f s: %.0f MB read, %.0f MB/s; memory %zu MB, gl error %x", q, f.pak.got / 1e6, f.pak.got / 1e6 / q, memUsed(), glGetError()); }
    loud.start([] { speaker(&g.sound); }, 2, 0x20000);
    f.r.crew.begin([] { if (threadGetSelf() != crew[0]) crew[3] = threadGetSelf(); });
    f.r.crew.wait();
    while (alive() && !g.failed) { SceneP a, b; if (g.scenes(a, b) && a != b) break; drew = 0; loading(1); }
    if (g.failed) { sorry("规则载入失败", ("tavern.rules 无法使用，请重新复制整个 tavern 文件夹。\n\n" + g.error).c_str()); end(); }
    say("game running after %.1f s, memory %zu MB", (nowMs() - t0) / 1000, memUsed());
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
    static const std::pair<u64, int> map[] = {{HidNpadButton_A, Input::A}, {HidNpadButton_B, Input::B}, {HidNpadButton_X, Input::X}, {HidNpadButton_Y, Input::Y}, {HidNpadButton_L, Input::L}, {HidNpadButton_R, Input::R},
        {HidNpadButton_ZL, Input::ZL}, {HidNpadButton_ZR, Input::ZR}, {HidNpadButton_Plus, Input::PLUS}, {HidNpadButton_Minus, Input::MINUS}, {HidNpadButton_StickL, Input::LS}, {HidNpadButton_StickR, Input::RS},
        {HidNpadButton_Left, Input::LEFT}, {HidNpadButton_Right, Input::RIGHT}, {HidNpadButton_Up, Input::UP}, {HidNpadButton_Down, Input::DOWN}};
    double prev = nowMs(), noted = prev, leave = 0, sum = 0, worst = 0, waited = 0;
    int frames = 0, slow = 0, heavy = 0;
    phase = 1;
    while (alive()) {
        double n = nowMs();
        float dt = (float)std::min(100.0, n - prev) / 1000;
        prev = n;
        padUpdate(&pad);
        u64 held = padGetButtons(&pad);
        Input in;
        for (auto &m : map) if (held & m.first) in.pad |= m.second;
        if ((in.pad & (Input::PLUS | Input::MINUS)) == (Input::PLUS | Input::MINUS)) { in.pad = 0; if (!leave) leave = n; if (n - leave > 1200) break; } else leave = 0;
        HidAnalogStickState l = padGetStickPos(&pad, 0), r = padGetStickPos(&pad, 1);
        auto axis = [](int v) { float q = v / 32767.f; return fabsf(q) < .16f ? 0.f : (q - (q > 0 ? .16f : -.16f)) / .84f; };
        in.lx = axis(l.x); in.ly = axis(l.y); in.rx = axis(r.x); in.ry = axis(r.y);
        HidTouchScreenState t = {};
        if (hidGetTouchScreenStates(&t, 1)) for (int i = 0; i < t.count && i < 4; i++) in.touch.push_back({(int)t.touches[i].finger_id, t.touches[i].x * W / 1280.f, t.touches[i].y * H / 720.f});
        if (argc > 1 && n - t0 > 20000) fault(argv[1], g, f);
        f.frame(in, W, H, dt);
        if (f.leave) break;
        double took = nowMs() - n;
        eglSwapBuffers(dpy, surf);
        double whole = nowMs() - n;
        beat++; frames++; sum += took; waited += whole - took; worst = std::max(worst, whole);
        if (whole > 45 && whole - took > 18) slow++; else if (slow) slow--;       // only where the graphics chip is what everybody waits for
        if (slow > 120) { if (const char *what = f.r.lighter()) say("picture too slow, now with %s", what); slow = 0; }
        if (took > 45) heavy++; else if (heavy) heavy--;
        if (heavy > 150 && f.r.dustMost > 2000) { f.r.dustMost = 2000; say("too much work for a picture, now with fewer particles"); }
        if (n - noted > 15000) {
            auto &p = f.r.spent;
            say("%.0f frames per second, %.1f ms of work (bones %.1f, ground %.1f, units %.1f, particles late %.1f) and %.1f ms of waiting, slowest %.0f ms; %d units, %d triangles, %d particles; %d sounds, %d left out; game second %lld, %d ms late; memory %zu of %zu MB, %zu for pictures; gl error %x", frames * 1000.0 / (n - noted), sum / frames, p[0] / frames, p[2] / frames, p[3] / frames, p[1] / frames, waited / frames, worst,
                f.r.drawn, f.r.triangles, f.r.specks, (int)g.sound.started, (int)g.sound.dropped, (long long)g.h.now / 1000, (int)g.behind, memUsed(), memHeap(), heapPictures() >> 20, glGetError());
            noted = n; frames = 0; sum = worst = waited = 0; p[0] = p[1] = p[2] = p[3] = 0;
        }
    }
    end();
}
