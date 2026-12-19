// The PC build: a window for playing, and unattended pictures for checking.
// usage: tavern <work> <src> [option=value ...] [pak=file] [size=1280x720] [speed=N] [shot=SEC:file.bmp] [@SEC:click:ID] [@SEC:select:UNIT] [@SEC:tap:x,y] [@SEC:hover:x,y] [@SEC:key:N]
#include "game.h"
#include <GL/wglext.h>
#include <mmsystem.h>
#include <cmath>
#include <cstdio>
#include <cstring>

static int W = 1280, H = 720;
static bool quit = false;
static Input in;
static const std::map<int, int> keyMap = [] {                  // Windows key -> the number the script knows it by
    std::map<int, int> m;
    for (int i = 0; i < 10; i++) m['0' + i] = 3 + i;
    for (int i = 0; i < 26; i++) m['A' + i] = 13 + i;
    m[VK_SPACE] = 39; m[VK_ESCAPE] = 66; m[VK_RETURN] = 67; m[VK_TAB] = 69;
    return m;
}();

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_CLOSE: case WM_DESTROY: quit = true; return 0;
        case WM_SIZE: W = std::max(1, (int)LOWORD(b)); H = std::max(1, (int)HIWORD(b)); break;
        case WM_MOUSEMOVE: in.mx = (short)LOWORD(b); in.my = (short)HIWORD(b); in.mouse = true; break;
        case WM_LBUTTONDOWN: in.left = true; SetCapture(w); break;
        case WM_LBUTTONUP: in.left = false; ReleaseCapture(); break;
        case WM_RBUTTONDOWN: in.right = true; break;
        case WM_RBUTTONUP: in.right = false; break;
        case WM_MOUSEWHEEL: in.wheel += (short)HIWORD(a) / 120.f; break;
        case WM_KEYDOWN: if (!(b >> 30 & 1)) { auto k = keyMap.find((int)a); if (k != keyMap.end()) in.keys.push_back(k->second); } break;
    }
    return DefWindowProcA(w, m, a, b);
}
static void *proc2(const char *n) {
    void *p = (void *)wglGetProcAddress(n);
    if (p && p != (void *)1 && p != (void *)2 && p != (void *)3 && p != (void *)-1) return p;
    return (void *)GetProcAddress(GetModuleHandleA("opengl32.dll"), n);
}
static bool bmp(const char *file) {
    std::vector<uint8_t> d((size_t)W * H * 4);
    glReadPixels(0, 0, W, H, GL_BGRA_EXT, GL_UNSIGNED_BYTE, d.data());
    for (size_t i = 3; i < d.size(); i += 4) d[i] = 255;
    BITMAPFILEHEADER f{0x4D42, (DWORD)(54 + d.size()), 0, 0, 54};
    BITMAPINFOHEADER i{40, W, H, 1, 32, 0, (DWORD)d.size(), 0, 0, 0, 0};
    FILE *o = fopen(file, "wb");
    if (!o) return false;
    fwrite(&f, 14, 1, o); fwrite(&i, 40, 1, o); fwrite(d.data(), 1, d.size(), o);
    fclose(o);
    return true;
}
// What each part of a picture costs: the middle of many timings, then what the chip counted.
static void timing(Front &f, const Scene &a, const Scene &b, int sec, int times) {
    static const char *part[Meter::PARTS] = {"shadow", "gap", "solid", "ground", "marks", "see", "dust", "face"};
    Meter &m = f.r.meter;
    std::vector<double> all[Meter::PARTS + 1];
    for (int k = 0; k < times; k++) {
        f.draw(a, b, 1, W, H);
        m.done(Meter::FACE); m.end();
        glFinish();
        m.clear(); m.collect();
        if (m.frames) { for (int i = 0; i < Meter::PARTS; i++) all[i].push_back(m.ms[i]); all[Meter::PARTS].push_back(m.whole); }
    }
    auto mid = [](std::vector<double> &v) { if (v.empty()) return 0.0; std::sort(v.begin(), v.end()); return v[v.size() / 4]; };
    printf("chip %d s:", sec);
    for (int i = 0; i < Meter::PARTS; i++) printf(" %s %.3f", part[i], mid(all[i]));
    printf(" all %.3f ms\n", mid(all[Meter::PARTS]));
    static const unsigned kind[] = {0x82EE, 0x82EF, 0x82F0, 0x82F7, 0x82F4, GL_SAMPLES_PASSED};      // vertices and primitives handed over, vertex shader runs, primitives left after clipping, fragment shader runs, pixels written
    static unsigned q[Meter::PARTS + 1][6];
    const char *ext = nullptr;
    auto gi = (PFNGLGETSTRINGIPROC)wglGetProcAddress("glGetStringi");
    int n = 0, have = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (int i = 0; i < n; i++) if (!strcmp((const char *)gi(GL_EXTENSIONS, i), "GL_ARB_pipeline_statistics_query")) have = 1;
    if (!have) { printf("no counters\n"); return; }
    if (!q[0][0]) for (auto &r : q) pGenQueries(6, r);
    int open = -1, order = 0;
    int who[Meter::PARTS + 1];
    m.tap = [&](int p) {
        if (open >= 0) { for (int i = 0; i < 6; i++) pEndQuery(kind[i]); who[open] = p; }
        if (p == Meter::FACE) { open = -1; return; }
        open = order++;
        for (int i = 0; i < 6; i++) pBeginQuery(kind[i], q[open][i]);
    };
    f.draw(a, b, 1, W, H);
    m.done(Meter::FACE); m.end();
    m.tap = nullptr;
    for (int k = 0; k < order; k++) {
        GLuint64 v[6] = {};
        for (int i = 0; i < 6; i++) pGetQueryObjectui64v(q[k][i], GL_QUERY_RESULT, &v[i]);
        printf("  %-7s vertices %9llu triangles %8llu vs %8llu clipped %8llu fs %9llu pixels %9llu\n", part[who[k]], v[0], v[1], v[2], v[3], v[4], v[5]);
    }
}
// Sound output: four buffers of 1024 frames in turn.
static std::atomic<bool> silent{false};
static void speaker(Sound *s) {
    WAVEFORMATEX f{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
    HWAVEOUT o;
    HANDLE e = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    if (waveOutOpen(&o, WAVE_MAPPER, &f, (DWORD_PTR)e, 0, CALLBACK_EVENT)) { printf("no sound output\n"); return; }
    static int16_t d[4][2048];
    static WAVEHDR h[4];
    for (int i = 0; i < 4; i++) { h[i].lpData = (LPSTR)d[i]; h[i].dwBufferLength = 4096; waveOutPrepareHeader(o, &h[i], sizeof h[i]); h[i].dwFlags |= WHDR_DONE; }
    while (!silent) {
        for (auto &q : h) if (q.dwFlags & WHDR_DONE) { q.dwFlags &= ~WHDR_DONE; s->mix((int16_t *)q.lpData, 1024); waveOutWrite(o, &q, sizeof q); }
        WaitForSingleObject(e, 50);
    }
    waveOutReset(o);
    waveOutClose(o);
}
#ifdef TAVERN_NVIDIA                                                       // ask for the second graphics chip of a laptop
extern "C" { __declspec(dllexport) unsigned long NvOptimusEnablement = 1; }
#endif
int main(int argc, char **argv) {
    if (argc < 3) return puts("usage: tavern <work> <src> [options]"), 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string work = argv[1], src = argv[2], pak = work + "/tavern.pak";
    struct Shot { int sec; std::string file; int step = 0; };      // step 1..15: a picture inside that second, after so many sixteenths
    std::vector<Shot> shots;
    float zoom = 1, small = 1;
    double runFor = 0;
    int bench = 0;
    bool bare = false, kinds = false;
    std::string wav, gallery;
    std::vector<std::string> views;
    bool plain = false;
    Game g;
    for (int i = 3; i < argc; i++) {
        std::string a = argv[i];
        size_t e = a.find('=');
        if (a[0] == '@' || e == std::string::npos) continue;
        std::string k = a.substr(0, e), v = a.substr(e + 1);
        if (k == "pak") pak = v;
        else if (k == "size") sscanf(v.c_str(), "%dx%d", &W, &H);
        else if (k == "wav") wav = v;
        else if (k == "bench") bench = atoi(v.c_str());             // after every shot: so many pictures of the same moment, and what each part of them costs the graphics chip
        else if (k == "kinds") kinds = v == "1";                    // which programs the surfaces of the pack ask for
        else if (k == "bare") bare = v == "1";                      // shots without the interface
        else if (k == "ground") plain = v == "simple";                  // ground=simple: without bumps and gloss, for comparing
        else if (k == "cam" || k == "view") views.push_back(k == "cam" ? work + "/shots/cam::" + v : v);      // view=<file without ending>:<light or nothing>:x,y[,dist]  a picture of any place after the shots, with its time
        else if (k == "gallery") gallery = v;                    // <prefix>:<u, a or m>:<s, w, a or d>  every look of a kind in rows, as pictures
        else if (k == "mute") silent = v == "1";
        else if (k == "run") runFor = atof(v.c_str());
        else if (k == "zoom") zoom = (float)atof(v.c_str());
        else if (k == "small") small = (float)atof(v.c_str());     // what lighter() does on a slow Switch
        else if (k == "bank") g.h.bankDir = v;
        else if (k == "autocam") g.autoCamera = v == "1";
        else if (k == "all") g.h.allComputers = v == "1";           // the computer plays for the player as well
        else if (k == "speed") g.speed = (float)atof(v.c_str());
        else if (k == "shot") { double at = atof(v.c_str()); int sec = (int)at; shots.push_back({sec, v.substr(v.find(':') + 1), (int)((at - sec) * 16 + .5) % 16}); }
        else g.h.options[k] = v;
    }
    SetProcessDPIAware();
    WNDCLASSA c{};
    c.style = CS_OWNDC; c.lpfnWndProc = proc; c.hInstance = GetModuleHandleA(nullptr); c.hCursor = LoadCursorA(nullptr, (LPCSTR)IDC_ARROW); c.lpszClassName = "tavern";
    RegisterClassA(&c);
    RECT r{0, 0, W, H};
    DWORD style = shots.empty() ? WS_OVERLAPPEDWINDOW : WS_POPUP;        // pictures are taken in a window without a frame that is never shown
    AdjustWindowRect(&r, style, FALSE);
    HWND w = CreateWindowA("tavern", "OpenTavern", style, 60, 40, r.right - r.left, r.bottom - r.top, nullptr, nullptr, c.hInstance, nullptr);
    HDC dc = GetDC(w);
    PIXELFORMATDESCRIPTOR p{sizeof p, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32};
    p.cDepthBits = 24; p.cStencilBits = 8;
    SetPixelFormat(dc, ChoosePixelFormat(dc, &p), &p);
    HGLRC g0 = wglCreateContext(dc);
    wglMakeCurrent(dc, g0);
    auto mk = (PFNWGLCREATECONTEXTATTRIBSARBPROC)wglGetProcAddress("wglCreateContextAttribsARB");
    int at[] = {WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 3, WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0};
    if (mk) if (HGLRC n = mk(dc, nullptr, at)) { wglMakeCurrent(dc, n); wglDeleteContext(g0); }
    printf("graphics: %s, %s\n", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    g.note = [](const std::string &s) { printf("%s\n", s.c_str()); };
    Front f(g);
    f.r.small.scale = small;
    f.ui.padHelp = true;
    f.zoom = zoom;
    std::string err;
    double t0 = nowMs();
    if (!shots.empty()) {                                     // unattended: step the game by hand
        if (!f.init(pak, proc2, err, nullptr)) return printf("graphics start failed: %s\n", err.c_str()), 1;
        printf("pack loaded in %.0f ms: %s\n", nowMs() - t0, f.r.story().c_str());
        if (kinds) for (auto &q : f.r.asked()) printf("kind %x: %d\n", q.first, q.second);
        if (!g.loadNow(work, src)) return printf("map failed to load: %s\n", g.error.c_str()), 1;
        int last = 0;
        for (auto &s : shots) last = std::max(last, s.sec);
        double worst = 0;
        int made = 0, before = 0;
        std::vector<int16_t> heard;
        for (int sec = 0; sec <= last; sec++) {
            bool soon = false;                                // particles need the moments before a picture as well
            for (auto &s : shots) soon |= sec <= s.sec && sec > s.sec - 3;
            for (int k = 0; k < 16; k++) {
                g.stepNow(62);
                SceneP a, b;
                if (soon && g.scenes(a, b)) f.draw(*a, *b, 1, W, H);
                for (auto &s : shots) if (s.sec == sec && s.step == k + 1 && g.scenes(a, b)) {
                    if (bare) { auto q = std::make_shared<Scene>(*b); q->ui.clear(); q->tags.clear(); q->msgs.clear(); q->fade = 0; a = b = q; }
                    f.draw(*a, *b, 1, W, H); glFinish();
                    printf("shot %s at %d s + %d/16: %s\n", s.file.c_str(), sec, s.step, bmp(s.file.c_str()) ? "saved" : "NOT SAVED");
                    if (made) if (auto *q = b->unit(made)) printf("   unit %d anim %c act %s age %.0f\n", made, q->anim, q->act.c_str(), q->age);
                }
                if (wav.empty()) continue;
                g.sound.drain();
                heard.resize(heard.size() + 2976 * 2);
                g.sound.mix(&heard[heard.size() - 2976 * 2], 2976);
            }
            SceneP a, b;
            g.scenes(a, b);
            bool act = false, hover = false;
            for (int i = 3; i < argc; i++) if (argv[i][0] == '@' && atoi(argv[i] + 1) == sec) {
                const char *q = strchr(argv[i], ':');
                if (!q) continue;
                std::string what(q + 1, strchr(q + 1, ':') ? strchr(q + 1, ':') - q - 1 : 0);
                const char *arg = strchr(q + 1, ':') + 1;
                int id = atoi(arg);
                float x = 0, y = 0;
                sscanf(arg, "%f,%f", &x, &y);
                if (what == "click") g.h.click(id);
                else if (what == "select") g.h.selectUnit(id);
                else if (what == "say") g.h.chat(arg);
                else if (what == "make") {                        // @60:make:Marine,1,-2,0[,behaviour] next to the middle of the view
                    char type[64] = "", plus[64] = ""; int owner = 1;
                    sscanf(arg, "%63[^,],%d,%f,%f,%63s", type, &owner, &x, &y, plus);
                    before = made;
                    made = g.h.makeUnit(type, owner, (int)((b->cx + x) * 4096), (int)((b->cy + y) * 4096), 270 * 4096);
                    if (*plus) g.h.battle->addBehavior(made, g.h.vm.str(plus), 1, nullptr, 0);
                }
                else if (what == "cast") {      // the unit made last; cast:Abil>  at the one made before it
                    std::string ab = arg; Ord o;
                    if (!ab.empty() && ab.back() == '>') { ab.pop_back(); o.kind = 2; o.unit = before; }
                    o.abil = ab;
                    printf("unit %d %s alive %d keeper %d has it %d, target %d\n", made, g.h.vm.cstr(g.h.units[made].type).c_str(), (int)g.h.units[made].alive, g.h.battle->st(made).keeper, (int)g.h.battle->st(made).def->can(ab), before);
                    printf("cast %s: %d (%s)\n", arg, (int)g.h.battle->order(made, o, 0), g.h.cat.find("abil", ab) ? g.h.battle->whyNot(made, g.h.battle->adef(ab)).c_str() : "no such ability");
                }
                else if (what == "key") { g.h.key(id, true); g.h.key(id, false); }
                else if (what == "pad") { Input q; f.px = f.px ? f.px : 1; q.pad = id; f.frame(q, W, H, .016f); Sleep(2); q.pad = 0; f.frame(q, W, H, .016f); printf("pad %d at %d s: pointer %.0f,%.0f\n", id, sec, f.px, f.py); act = true; }
                else if (what == "hover") { f.px = x; f.py = y; f.showPointer = hover = true; }
                else if (what == "tap" || what == "right") { f.draw(*a, *b, 1, W, H); printf("%s %.0f,%.0f at %d s: button %d, unit %d\n", what.c_str(), x, y, sec, f.ui.hit(x, y), f.r.pick(x, y)); f.press(x, y, what == "right"); act = true; }
            }
            if (act) g.stepNow(124);
            for (auto &s : shots) if (s.sec == sec && !s.step) {
                g.scenes(a, b);
                if (bare) { auto q = std::make_shared<Scene>(*b); q->ui.clear(); q->tags.clear(); q->msgs.clear(); q->fade = 0; a = b = q; }
                f.draw(*a, *b, 1, W, H);
                if (hover) { Sleep(150); }
                double n = nowMs();
                f.draw(*a, *b, 1, W, H);
                glFinish();
                worst = std::max(worst, nowMs() - n);
                if (s.sec % 2) for (auto &u : b->units) { std::string t = g.h.vm.cstr(g.h.units[u.id].type); if (fabsf(u.x - f.cam.x) < 18 && fabsf(u.y - f.cam.y) < 12) printf("   unit %d %s owner %d at %.1f,%.1f,%.1f look %d anim %c life %.0f/%.0f\n", u.id, t.c_str(), u.owner, u.x, u.y, u.h, u.look, u.anim, u.life, u.lifeMax); }
                for (int i = 3; i < argc; i++) if (!strcmp(argv[i], "parts")) for (auto &u : b->ui) printf("   part #%d type %d dialog %d unit %d at %.0f,%.0f size %.0fx%.0f alpha %.2f style %s color %08X image %s (type %d) text {%s} tip {%s}\n", u.control, u.type, u.owner, u.unit, u.x, u.y, u.w, u.h, u.alpha, u.style.c_str(), u.color, u.image.c_str(), u.imageType, u.text.c_str(), u.tip.c_str());
                for (int i = 3; i < argc; i++) if (!strcmp(argv[i], "things")) for (auto &t : b->things) {      // models that are not units, with the first name each is known by
                    std::string what;
                    for (auto &l : g.maker.looks) if (l.second == t.look && (what.empty() || l.first.size() < what.size())) what = l.first;
                    float lo[3] = {}, hi[3] = {};
                    if (t.look >= 0) f.r.box(t.look, lo, hi);
                    printf("   thing %s on unit %d %s at %.1f,%.1f,%.1f scale %.2f width %.1f age %.0f %s%s\n", what.c_str(), t.unit, t.unit > 0 && t.unit < (int)g.h.units.size() ? g.h.vm.cstr(g.h.units[t.unit].type).c_str() : "", t.x, t.y, t.h, t.scale, (hi[0] - lo[0]) * t.scale, t.age, t.beam ? "beam " : "", t.act.c_str());
                }
                int buttons = 0;
                for (auto &u : b->ui) buttons += u.type == 3;
                printf("shot %s at %d s: camera %.1f,%.1f,%.1f, %d units, %d triangles, %d particles, %zu interface parts, %d buttons, %.1f ms, gl error %d, frames %llx, %s\n", s.file.c_str(), sec, f.cam.x, f.cam.y, f.cam.dist, f.r.drawn, f.r.triangles, f.r.specks, b->ui.size(), buttons, nowMs() - n, (int)glGetError(), (unsigned long long)b->frames, bmp(s.file.c_str()) ? "saved" : "NOT SAVED");
                if (bench) timing(f, *a, *b, sec, bench);
            }
        }
        if (!gallery.empty()) {
            size_t q1 = gallery.rfind(':'), q0 = gallery.rfind(':', q1 - 1);
            char kind = gallery[q0 + 1], anim = gallery[q1 + 1];
            std::vector<std::pair<std::string, int>> all;
            for (auto &l : g.maker.looks) if (kind == 'u' ? l.first[1] != ':' && l.first[1] != '/' : l.first[0] == kind && (l.first[1] == ':' || l.first[1] == '/')) all.push_back(l);
            std::sort(all.begin(), all.end());
            SceneP a, b;
            g.scenes(a, b);
            for (size_t page = 0; page * 50 < all.size(); page++) {
                auto s = std::make_shared<Scene>(*b);
                s->units.clear(); s->things.clear(); s->missiles.clear(); s->ui.clear(); s->tags.clear(); s->msgs.clear(); s->fade = 0;
                for (size_t i = page * 50; i < all.size() && i < page * 50 + 50; i++) {
                    SUnit u;
                    float lo[3], hi[3];
                    f.r.box(all[i].second, lo, hi);
                    u.id = 5000 + (int)i; u.look = all[i].second; u.team = u.owner = 2; u.anim = anim; u.face = 250; u.life = u.lifeMax = 10;
                    u.scale = std::min(4.f, 2.3f / std::max(.1f, std::max(std::max(hi[0] - lo[0], hi[1] - lo[1]), (hi[2] - std::min(0.f, lo[2])) * .9f)));
                    u.x = s->cx - 13.f + (i % 50 % 10) * 2.9f; u.y = s->cy + 8.2f - (i % 50 / 10) * 3.9f; u.h = std::max(.1f, -lo[2] * u.scale);
                    s->units.push_back(u);
                    s->tags.push_back({all[i].first.substr(0, 22), u.x, u.y - 1.5f, -1.f, 0, 0xFFFFFFFF});
                }
                SceneP was = s;
                for (int k = 0; k < 40; k++) {                  // let it move and give off sparks for a while
                    auto n = std::make_shared<Scene>(*was);
                    n->t += 62;
                    for (auto &u : n->units) u.age += 62;
                    f.draw(*was, *n, 1, W, H);
                    was = n;
                }
                glFinish();
                std::string file = gallery.substr(0, q0) + "_" + std::to_string(page) + ".bmp";
                printf("gallery %s: %d of %zu, gl error %d, %s\n", file.c_str(), f.r.drawn, all.size(), (int)glGetError(), bmp(file.c_str()) ? "saved" : "NOT saved");
            }
        }
        if (plain) f.r.fine = false;
        for (auto &v : views) {
            size_t q1 = v.rfind(':'), q0 = v.rfind(':', q1 - 1);
            SceneP a, b;
            g.scenes(a, b);
            auto s = std::make_shared<Scene>(*b);
            s->ui.clear(); s->tags.clear(); s->msgs.clear(); s->fade = 0; s->world = true;
            if (q1 > q0 + 1) s->light = v.substr(q0 + 1, q1 - q0 - 1);
            sscanf(v.c_str() + q1 + 1, "%f,%f,%f", &s->cx, &s->cy, &s->dist);
            double sum = 0, best = 1e9;
            for (int k = 0; k < 40; k++) {                      // particles start, then the time is taken
                auto n = std::make_shared<Scene>(*s);
                n->t += 62;
                glFinish();
                double t = nowMs();
                f.draw(*s, *n, 1, W, H);
                glFinish();
                if (k >= 20) { sum += nowMs() - t; best = std::min(best, nowMs() - t); }
                s = n;
            }
            std::string file = v.substr(0, q0) + ".bmp";
            printf("view %s light %s at %.1f,%.1f: %d triangles, %.2f ms on average, %.2f at best, gl error %d, %s\n", file.c_str(), s->light.c_str(), s->cx, s->cy, f.r.triangles, sum / 20, best, (int)glGetError(), bmp(file.c_str()) ? "saved" : "NOT saved");
        }
        FILE *o = fopen((work + "/wanted_images.txt").c_str(), "ab");
        for (auto &m : f.ui.missing) { printf("image not in the pack: %s\n", m.c_str()); if (o) fprintf(o, "%s\n", m.c_str()); }
        if (o) fclose(o);
        for (auto &m : g.h.battle->missing) if (m.first.compare(0, 5, "model") == 0) printf("%s x%d\n", m.first.c_str(), m.second);
        if (!wav.empty()) {
            uint32_t n = (uint32_t)heard.size() * 2, h[11] = {0x46464952, 36 + n, 0x45564157, 0x20746D66, 16, 0x20001, 48000, 192000, 0x100004, 0x61746164, n};
            if (FILE *q = fopen(wav.c_str(), "wb")) { fwrite(h, 1, 44, q); fwrite(heard.data(), 1, n, q); fclose(q); }
            printf("sounds started %d, dropped %d, not in the pack:", (int)g.sound.started, (int)g.sound.dropped);
            for (auto &u : g.sound.unknown) printf(" %s(%d)", u.first.c_str(), u.second);
            printf("\n");
        }
        g.sound.stop();
        return 0;
    }
    ShowWindow(w, SW_SHOW);
    auto pump = [&] { MSG m; while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } };
    g.start(work, src);
    double drew = 0;
    auto loading = [&](float part) { if (nowMs() - drew < 30) return; drew = nowMs(); pump(); f.ui.loading(part, "正在载入", W, H); SwapBuffers(dc); };
    if (!f.init(pak, proc2, err, loading)) { g.stop(); return printf("graphics start failed: %s\n", err.c_str()), 1; }
    std::thread loud(speaker, &g.sound);
    while (!quit && !g.running && !g.failed) { loading(1); Sleep(5); }
    if (g.failed) { printf("map failed to load: %s\n", g.error.c_str()); silent = true; loud.join(); g.stop(); return 1; }
    printf("ready after %.0f ms\n", nowMs() - t0);
    auto vsync = (PFNWGLSWAPINTERVALEXTPROC)wglGetProcAddress("wglSwapIntervalEXT");
    if (vsync) vsync(1);
    double prev = nowMs(), from = prev, longest = 0, sum = 0;
    int frames = 0;
    while (!quit && !f.leave) {
        if (runFor > 0 && nowMs() - from > runFor * 1000) break;
        pump();
        double n = nowMs();
        float dt = (float)std::min(100.0, n - prev) / 1000;
        prev = n;
        in.rx = in.ry = 0;
        if (GetForegroundWindow() == w) { in.rx = (GetAsyncKeyState(VK_RIGHT) < 0) - (GetAsyncKeyState(VK_LEFT) < 0); in.ry = (GetAsyncKeyState(VK_UP) < 0) - (GetAsyncKeyState(VK_DOWN) < 0); }
        f.frame(in, W, H, dt);
        glFinish();
        double took = nowMs() - n;
        if (++frames > 5) longest = std::max(longest, took);
        sum += took;
        in.keys.clear(); in.wheel = 0;
        SwapBuffers(dc);
    }
    silent = true;
    loud.join();
    printf("sounds started %d, dropped %d\n", (int)g.sound.started, (int)g.sound.dropped);
    printf("%d frames, %.2f ms each on average, slowest %.1f ms\n", frames, sum / std::max(1, frames), longest);
    g.stop();
    return 0;
}
