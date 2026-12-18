#include "game.h"
#include "brain.h"
#include <algorithm>
#include <chrono>
#include <cmath>

double nowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// ---------------------------------------------------------------- simulation
bool Game::loadNow(const std::string &work, const std::string &src) {
    std::vector<std::string> roots, data;
    if (!match) { from = work; scripts = src; steer = autoCamera; }
#include "paths.inc"
    bool one = src.empty();                                       // no script folder given: everything comes from one file
    if (one ? !h.loadRules(work + "/tavern.rules") : !h.load(roots, data, work + "/map")) { error = h.vm.errors.empty() ? "map files not found in " + work : h.vm.errors[0]; return false; }
    h.onScreen = [](int, const std::string &, float &x, float &y) { x = y = 0; return true; };      // carried dialogs stay relative here; drawing adds the unit's place
    mind = brain::attach(h);                                 // the trained computer player: brain.net beside the map data, without it the written rules play
    if (auto n = std::make_shared<brain::Net>(); n->load(h.options.count("brain") ? h.options["brain"] : work + "/brain.net")) { mind->nets.push_back(n); mind->dice = h.seed | 1; }
    if (note) note(mind->nets.empty() ? "computer players: written rules, no usable brain.net" : mind->map.good ? "computer players: brain.net" : "computer players: written rules, brain.net does not fit this version of the map");
    canThink = !mind->nets.empty() && mind->map.good;
    if (!match && !h.bankDir.empty()) readSettings();
    if (!canThink && level > 1) level = 1;
    if (!match && !h.options.count("ai.net")) levelOptions(h, level);
    if (!match) { maker.reach = effects == 0 ? 35.f : effects == 2 ? 65.f : 45.f; maker.sparksMost = effects == 0 ? 200 : effects == 2 ? 1000 : 400; }
    if (looksReady) maker.listen(h);
    h.begin();
    return true;
}
// The computer players' level, as options their script reads at every decision: easy plays the written rules with chance and late
// upgrades, normal the written rules, hard the trained network with some chance, expert the network as it is.
void Game::levelOptions(Host &h, int n) {
    static const char *easy[][2] = {{"ai.learned", "0"}, {"ai.noise", "60"}, {"ai.whim", "600"}, {"ai.l2", "3"}, {"ai.l3", "6"}, {"ai.l4", "9"}, {"ai.l5", "11"}, {"ai.l6", "13"}};
    for (auto &e : easy) if (n == 0) h.options[e[0]] = e[1]; else h.options.erase(e[0]);
    h.options["ai.net"] = n >= 2 ? "1" : "0";
    if (n == 2) h.options["ai.heat"] = "60"; else h.options.erase("ai.heat");
}
void Game::readSettings() {                                         // settings.txt, or computer.txt of the versions before
    int c = -1;
    if (FILE *f = fopen((h.bankDir + "/settings.txt").c_str(), "r")) {
        char k[32]; int v;
        while (fscanf(f, " %31[^=]=%d", k, &v) == 2) {
            const std::string s = k;
            if (s == "computer") c = v; else if (s == "picture") picture = std::max(0, std::min(3, v)); else if (s == "effects") effects = std::max(0, std::min(2, v));
        }
        fclose(f);
    } else if (FILE *f = fopen((h.bankDir + "/computer.txt").c_str(), "r")) { int on; if (fscanf(f, "%d", &on) == 1) c = on ? 3 : 1; fclose(f); }
    if (c >= 0) level = std::max(0, std::min(3, c));
}
void Game::writeSettings() {
    if (h.bankDir.empty()) return;
    if (FILE *f = fopen((h.bankDir + "/settings.txt").c_str(), "w")) { fprintf(f, "computer=%d\npicture=%d\neffects=%d\n", (int)level, (int)picture, (int)effects); fclose(f); }
}
void Game::setLevel(int n) {
    post([this, n](Host &h) {
        level = canThink ? (n + 4) % 4 : (n + 2) % 2;
        levelOptions(h, level);
        static const char *name[] = {"easy", "normal", "hard", "expert"};
        if (note) note(std::string("computer players: ") + name[level]);
        writeSettings();
    });
}
void Game::setLook(int p, int e) {
    picture = (p + 4) % 4; effects = (e + 3) % 3;
    post([this](Host &) {
        maker.reach = effects == 0 ? 35.f : effects == 2 ? 65.f : 45.f;
        maker.sparksMost = effects == 0 ? 200 : effects == 2 ? 1000 : 400;
        writeSettings();
    });
}
// Another match: everything the last one made goes, the player's settings and saved things stay.
void Game::again() {
    double t = nowMs();
    { std::lock_guard<std::mutex> l(m); todo.clear(); a = b = nullptr; }
    sound.hush();
    auto options = h.options;
    auto bank = h.bankDir, id = h.playerId;
    int human = h.human, players = h.players;
    bool all = h.allComputers;
    uint32_t seed = (h.seed ^ (uint32_t)(t * 977)) * 1664525u | 1;
    mind.reset();
    h.~Host();
    new (&h) Host;
    h.options = options; h.bankDir = bank; h.playerId = id; h.human = human; h.players = players; h.allComputers = all; h.seed = seed;
    maker.forget();
    autoCamera = steer;
    match++;
    if (!loadNow(from, scripts)) { failed = true; if (note) note("no further match: " + error); return; }
    h.advance(62);
    publish();
    renewing = false;
    if (note) note("match " + std::to_string(match + 1) + " ready after " + std::to_string((int)(nowMs() - t)) + " ms");
}
void Game::publish() {
    auto s = maker.make(h);
    s->real = nowMs();
    sound.listen(s->cx, s->cy, s->dist);
    for (auto &c : h.cues) sound.cue(c);
    h.cues.clear();
    std::lock_guard<std::mutex> l(m);
    a = b ? b : s;
    b = s;
}
void Game::commands() {
    std::vector<std::function<void(Host &)>> l;
    { std::lock_guard<std::mutex> q(m); l.swap(todo); }
    for (auto &f : l) f(h);
}
// On a small screen nobody wants to steer the view during a fight: the map has a button for that, pressed once for the player.
void Game::camera() {
    if (!autoCamera || h.now / 62 % 16) return;
    auto at = [&](const char *name) { auto v = h.vm.globalAt.find(name); return v == h.vm.globalAt.end() ? -1 : v->second; };      // the script's own names: the button, and whether the view follows
    int button = at("gv_e5B7A6E4B88AE8A792E58A9FE883BDE5AFB9E8AF9DE6A186E9959CE5A4B4E8B79FE99A8FE68C89E992AE"), on = at("gv_e78EA9E5AEB6E9959CE5A4B4E6ADA3E59CA8E8B79FE99A8F");
    if (button < 0 || on < 0) { autoCamera = false; if (note) note("no automatic battle camera in this version of the map"); return; }
    if (h.vm.mem[on + h.human]) { autoCamera = false; if (note) note("automatic battle camera switched on"); return; }
    h.click(h.vm.mem[button]);                                  // does nothing as long as the button is not on the screen
}
void Game::stepNow(int ms) { if (renewing && !failed) again(); for (; ms > 0; ms -= 62) { commands(); camera(); h.advance(62); publish(); } }
void Game::start(const std::string &work, const std::string &src) {
    th.start([this, work, src] {
        double t = nowMs();
        if (!loadNow(work, src)) { failed = true; return; }
        if (note) note("map loaded in " + std::to_string((int)(nowMs() - t)) + " ms");
        while (!looksReady && !quit) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        maker.listen(h);
        loop();
    }, 1, 0x1000000);
    if (!th.joinable()) { error = "no thread for the game"; failed = true; }
}
void Game::loop() {
    double last = nowMs(), owed = 0, worst = 0, noted = last;
    running = true;
    while (!quit) {
        if (renewing) {
            if (failed) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
            again();
            last = noted = nowMs(); owed = worst = 0;
        }
        double n = nowMs();
        owed += (n - last) * speed;
        last = n;
        behind = (int)owed;
        if (owed < 62) { std::this_thread::sleep_for(std::chrono::milliseconds(std::max(1, std::min(8, (int)(62 - owed))))); continue; }
        if (owed > 400) owed = 400;                             // after a long script burst the game goes on, it does not race to catch up
        commands();
        camera();
        h.advance(62);
        owed -= 62;
        publish();
        worst = std::max(worst, nowMs() - n);
        if (n - noted > 30000) { if (note) note("game second " + std::to_string(h.now / 1000) + ": slowest step " + std::to_string((int)worst) + " ms; " + h.stats);
            if (note && mind && mind->thoughts) { char s[96]; snprintf(s, sizeof s, "computer players: %d decisions, %.2f ms each, longest %.2f ms", mind->thoughts, mind->spent / mind->thoughts, mind->longest); note(s); mind->thoughts = 0; mind->spent = mind->longest = 0; }
            noted = n; worst = 0; }
    }
}
void Game::stop() { quit = true; if (th.joinable()) th.join(); sound.stop(); }

// ---------------------------------------------------------------- front end
bool Front::init(const std::string &file, GetProc gp, std::string &err, const std::function<void(float)> &progress) {
    if (!glStart(gp, err)) return false;
    if (!pak.open(file)) { err = "cannot read " + file; return false; }
    if (!ui.init(pak, r, err)) return false;
    if (!r.init(pak, g.maker, err, progress)) return false;
    g.maker.load([this](const char *n) { return pak.text(n); });
    if (!g.sound.init(file) && g.note) g.note("no sounds in the pack");
    g.looksReady = true;
    return true;
}
void Front::pan(const Scene &s, float dx, float dy) {
    if (s.locked || (!dx && !dy)) return;
    if (!own) { ox = cam.x; oy = cam.y; own = true; }
    ox += dx; oy += dy;
    if (s.bounded) { ox = std::min(std::max(ox, s.bound[0]), s.bound[2]); oy = std::min(std::max(oy, s.bound[1]), s.bound[3]); }
    ownAt = nowMs();
    float x = ox, y = oy;
    g.post([x, y](Host &h) { h.scroll(x - h.view.x.v, y - h.view.y.v); });
}
void Front::press(float x, float y, bool second, bool finger) {
    int c = ui.hit(x, y), u = 0;
    if (c >= Ui::AGAIN) {                                       // the port's own choices; from the page of the keys they are asked twice
        g.sound.play("UI_ActionButtonSelect");
        if (c == Ui::WATCH) { ui.ending = false; return; }
        if (c == Ui::LEVEL) { g.setLevel(g.level + 1); ui.sure = 0; return; }
        if (c == Ui::PICTURE) { g.setLook(g.picture + 1, g.effects); ui.sure = 0; return; }
        if (c == Ui::EFFECTS) { g.setLook(g.picture, g.effects + 1); ui.sure = 0; return; }
        if (!ui.ending && ui.sure != c) { ui.sure = c; return; }
        if (c == Ui::AGAIN) { g.renewing = true; renewAt = nowMs(); } else leave = true;
        ui.menu = ui.ending = false; ui.sure = 0;
        return;
    }
    if (ui.ending) return;
    ui.sure = 0;
    if (finger && !c && !ui.menu && !ui.open) {                 // a finger is not a mouse: what is closest counts
        u = r.pick(x, y);
        if (!u) c = ui.hit(x, y, high * .035f);
        if (!u && !c) u = r.pick(x, y, high * .04f);
    }
    if (ui.menu) {                                              // the port's own page
        ui.menu = false;
        g.sound.play("UI_ActionButtonSelect");
        if (int n = c > Ui::PAGE ? c - Ui::PAGE : 0) g.post([n](Host &h) { h.key(n, true); h.key(n, false); });
        return;
    }
    if (int o = ui.open) {                                      // an entry of the open list, or anywhere else to close it
        ui.open = 0;
        g.sound.play(c < 0 ? "UI_DropdownListSelect" : "UI_DropdownClose");
        if (c < 0) g.post([o, c](Host &h) { h.choose(o, -c); });
        return;
    }
    if (c) {
        if (second) return;
        if (c == Ui::PAGE) { ui.menu = true; return; }
        if (c > Ui::PAGE) { int n = c - Ui::PAGE; g.post([n](Host &h) { h.key(n, true); h.key(n, false); }); return; }
        if (ui.typeOf(c) == 6) { ui.open = c; g.sound.play("UI_DropdownSelect"); return; }
        g.sound.play("UI_ActionButtonSelect"); g.post([c](Host &h) { h.click(c); });
        return;
    }
    if (!u) u = r.pick(x, y);
    if (!second) { Game *q = &g; g.post([u, q](Host &h) { h.selectUnit(u); q->maker.speak(h, u); }); return; }
    float wx, wy;
    if (!r.ground(x, y, wx, wy)) return;
    g.post([u, wx, wy](Host &h) { h.smart(u, wx, wy); });
}
void Front::draw(const Scene &was, const Scene &is, float u, int W, int H) {
    auto mix = [&](float a, float b) { return a + (b - a) * u; };
    g.maker.enlarge = (H < 900 || ui.phone) && ui.padHelp;
    g.maker.shapeW = W; g.maker.shapeH = H;
    ui.level = g.level; ui.picture = g.picture; ui.effects = g.effects;
    if (g.picture != looked[0] || g.effects != looked[1]) { looked[0] = g.picture; looked[1] = g.effects; if (g.note) g.note(std::string("picture: ") + r.choose(looked[0], looked[1])); }
    if (match != g.match) { match = g.match; sawEnd = ui.ending = ui.menu = own = false; ui.open = 0; hovered = 0; }
    if (is.ended && !sawEnd) { sawEnd = ui.ending = true; ui.menu = false; ui.open = 0; }
    bool jump = hypotf(is.cx - was.cx, is.cy - was.cy) > 12;
    cam.x = jump ? is.cx : mix(was.cx, is.cx); cam.y = jump ? is.cy : mix(was.cy, is.cy);
    cam.dist = mix(was.dist, is.dist) * zoom; cam.pitch = mix(was.pitch, is.pitch); cam.yaw = mix(was.yaw, is.yaw); cam.fov = mix(was.fov, is.fov); cam.lift = mix(was.lift, is.lift);
    if (own) {                                                  // the player's own scrolling shows at once, the simulation follows
        if (is.locked || (nowMs() - ownAt > 250 && is.real > ownAt + 120)) own = false; else { cam.x = ox; cam.y = oy; }
    }
    r.frame(was, is, u, cam, W, H);
    ui.draw(is, px, py, showPointer, W, H, nowMs(), cursor);
    if (int o = ui.over(); o != hovered) {                      // the map makes some buttons move under the pointer
        int was = hovered;
        hovered = o;
        g.post([was, o](Host &h) { h.click(was, 7); h.click(o, 6); });
    }
}
// The cross goes from one button or card to the next.
void Front::jump(int dir) {
    float dx = dir == Input::LEFT ? -1.f : dir == Input::RIGHT ? 1.f : 0, dy = dir == Input::UP ? -1.f : dir == Input::DOWN ? 1.f : 0, best = 1e9f, bx = 0, by = 0;
    auto look = [&](float x, float y) {
        float a = (x - px) * dx + (y - py) * dy, c = fabsf((x - px) * dy) + fabsf((y - py) * dx);
        if (a < 6 || c > a * 2.2f + 8) return;
        float d = a + c * 2;
        if (d < best) { best = d; bx = x; by = y; }
    };
    ui.each([&](float x, float y, float w, float h) { look(x + w / 2, y + h / 2); });
    if (!ui.open && !ui.menu && !ui.ending) for (auto &u : r.units()) {
        if (u.anim == 'd' || u.look < 0) continue;
        float x, y;
        if (!r.project(u.x, u.y, r.height(u.x, u.y) + u.h + r.bodyHeight(u) * .5f, x, y) || x < 4 || y < 4 || x > wide - 4 || y > high - 4) continue;
        if (r.pick(x, y) == u.id && !ui.hit(x, y)) look(x, y);
    }
    if (best < 1e9f) { px = bx; py = by; }
}
void Front::padKeys(int pad, double ms) {
    static const std::pair<int, int> keys[] = {{Input::X, 17}, {Input::Y, 34}, {Input::ZL, 31}, {Input::ZR, 19}, {Input::R, 30}, {Input::L, 35}, {Input::MINUS, 15}, {Input::PLUS, 38}, {Input::B, 66}};
    int fresh = pad & ~wasPad;
    if (ui.ending) { if (fresh & Input::B) ui.ending = false; fresh = 0; }
    if (fresh & Input::LS) { ui.menu = !ui.menu; ui.open = ui.sure = 0; }
    if (ui.menu || ui.open) { if (fresh & Input::B) { ui.menu = false; ui.open = 0; } fresh = 0; }
    if (int c = fresh & Input::B ? ui.closer() : 0) { g.post([c](Host &h) { h.click(c); }); fresh &= ~Input::B; }        // a window with a cross closes
    if (fresh & Input::B && ui.quits()) { g.post([](Host &h) { h.key(29, true); h.key(29, false); }); fresh &= ~Input::B; }          // 放弃 [Q]
    if (ui.watches()) for (int b : {Input::L, Input::R}) if (fresh & b) { int n = b == Input::L ? 13 : 16; g.post([n](Host &h) { h.key(n, true); h.key(n, false); }); fresh &= ~b; }      // the one before, the next
    for (auto &k : keys) if (fresh & k.first) { int n = k.second; g.post([n](Host &h) { h.key(n, true); h.key(n, false); }); }     // the map's own hotkeys
    if (fresh & Input::B) g.post([](Host &h) { h.selectUnit(0); });
    if (fresh & Input::RS) zoom = zoom > .9f ? .7f : 1;
    const int cross = Input::LEFT | Input::RIGHT | Input::UP | Input::DOWN;
    int now = pad & cross;
    if (now && now != hold) { jump(now & -now); holdAt = ms + 260; }
    else if (now && ms > holdAt) { jump(now & -now); holdAt = ms + 110; }
    if (now) showPointer = cursor = true;
    hold = now;
    wasPad = pad;
}
void Front::frame(const Input &in, int W, int H, float dt) {
    wide = (float)W; high = (float)H;
    SceneP a, b;
    if (!g.scenes(a, b)) {
        if (g.renewing) ui.loading(g.failed ? 1 : 1 - expf((float)(renewAt - nowMs()) / 4000), g.failed ? "载入失败，请重新启动游戏" : "正在准备新的一局", W, H);
        wasPad = in.pad; wasL = wasR = false; fingers = 0;
        return;
    }
    double ms = nowMs();
    float k = cam.dist * dt * 1.1f;
    pan(*b, in.rx * k, in.ry * k);
    if (in.pad || in.lx || in.ly) ui.marks = true; else if (in.mouse || !in.touch.empty()) ui.marks = false;
    padKeys(in.pad, nowMs());
    if (in.back) { if (ui.ending) ui.ending = false; else if (ui.open) ui.open = 0; else ui.menu = !ui.menu; ui.sure = 0; }
    if (in.taken) dragging = true;
    if (in.wheel) zoom = std::min(1.5f, std::max(.45f, zoom * powf(.92f, in.wheel)));
    if (in.mouse) { px = in.mx; py = in.my; showPointer = true; cursor = false; }
    if (in.lx || in.ly) {                                       // the pad moves a pointer, faster the further the stick is pushed
        float p = H * 1.35f * dt;
        px = std::min(W - 1.f, std::max(0.f, px + in.lx * fabsf(in.lx) * p)); py = std::min(H - 1.f, std::max(0.f, py - in.ly * fabsf(in.ly) * p));
        showPointer = cursor = true;
    }
    // touch: tap = click, hold = explanation or right button, one finger drags the view, two fingers zoom
    if (!in.touch.empty()) {
        cursor = false;
        const Touch &t = in.touch[0];
        if (!fingers) { sx = lastX = t.x; sy = lastY = t.y; downAt = ms; dragging = longDone = false; px = t.x; py = t.y; showPointer = true; ui.pressed = downHit = ui.hit(t.x, t.y); }
        if (in.touch.size() >= 2) {
            float d = hypotf(in.touch[0].x - in.touch[1].x, in.touch[0].y - in.touch[1].y);
            if (fingers >= 2 && pinch > 10 && d > 10) zoom = std::min(1.5f, std::max(.45f, zoom * pinch / d));
            pinch = d; dragging = true; ui.pressed = 0;
        } else if (fingers >= 2) { lastX = t.x; lastY = t.y; }
        else {
            if (!dragging && hypotf(t.x - sx, t.y - sy) > H * .035f && !(downHit && ui.hit(t.x, t.y) == downHit)) { dragging = true; ui.pressed = 0; }
            if (dragging) { float q = 1 / std::max(1.f, r.perUnit()); pan(*b, (lastX - t.x) * q, (t.y - lastY) * q / .83f); }
            lastX = t.x; lastY = t.y;
            if (!dragging && !longDone && ms - downAt > 480) { longDone = true; if (!ui.tipAt(t.x, t.y)) press(t.x, t.y, true); }
        }
        fingers = (int)in.touch.size();
    } else if (fingers) {
        if (!dragging && !longDone) press(lastX, lastY, false, true);
        fingers = 0; ui.pressed = 0;
        showPointer = false;
    }
    bool l = in.left || in.pad & Input::A, rr = in.right;
    if (l && !wasL) ui.pressed = ui.hit(px, py);
    if (!l && wasL) { press(px, py, false); ui.pressed = 0; }
    if (rr && !wasR) press(px, py, true);
    wasL = l; wasR = rr;
    for (int key : in.keys) g.post([key](Host &h) { h.key(key, true); h.key(key, false); });
    g.scenes(a, b);
    float u = (float)((ms - b->real) / std::max(1.0f, 62.0f / g.speed));
    draw(*a, *b, std::min(1.f, std::max(0.f, u)), W, H);
}
