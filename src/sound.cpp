#include "sound.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>

static std::vector<std::string> cut(const std::string &s, char c) {
    std::vector<std::string> o(1);
    for (char q : s) if (q == c) o.emplace_back(); else o.back() += q;
    return o;
}

bool Sound::init(const std::string &file) {
    if (!pak.open(file)) return false;
    for (auto &l : cut(pak.text("sounds.tsv"), '\n')) {
        auto f = cut(l, '\t');
        if (f.size() < 8) continue;
        Entry e;
        e.cat = f[1];
        for (int i = 0; i < 2; i++) { e.v[i] = (float)atof(f[2 + i].c_str()); e.p[i] = (float)atof(f[4 + i].c_str()); }
        e.loop = f[6] == "0";
        e.files = cut(f[7], ' ');
        entries[f[0]] = e;
    }
    for (auto &l : cut(pak.text("music.tsv"), '\n')) { auto f = cut(l, '\t'); if (f.size() > 1) tracks[f[0]] = cut(f[1], ' '); }
    th.start([this] {
        while (!quit) {
            std::vector<Cue> l;
            {
                std::unique_lock<std::mutex> q(m);
                busy = false;
                wake.wait_for(q, std::chrono::milliseconds(50), [this] { return quit || !todo.empty() || songOver; });
                l.swap(todo);
                busy = true;
            }
            for (auto &c : l) take(c);
            if (songOver.exchange(false)) song();
            sweep();
        }
        sweep();
    }, 2, 0x40000);
    return !entries.empty();
}
void Sound::stop() { quit = true; wake.notify_all(); if (th.joinable()) th.join(); }
Sound::~Sound() {
    stop();
    for (int i = 0; i < lives; i++) delete live[i];
    Order o;
    while (orders.get(o)) delete o.v;
    sweep();
}
void Sound::sweep() { Voice *v; while (finished.get(v)) delete v; }
void Sound::send(const Order &o) { if (!orders.put(o) && o.v) { delete o.v; dropped++; } }
int Sound::cat(const std::string &name) {
    auto i = cats.find(name);
    if (i != cats.end()) return i->second;
    if (cats.size() >= 64) return -1;
    const int n = (int)cats.size();
    cats[name] = n;
    return n;
}
void Sound::cue(const Cue &c) { { std::lock_guard<std::mutex> q(m); if (todo.size() > 300) { dropped++; return; } todo.push_back(c); } wake.notify_all(); }
void Sound::drain() {
    for (int i = 0; i < 2000; i++) { { std::lock_guard<std::mutex> q(m); if (todo.empty() && !busy) return; } std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
}
Sound::ClipP Sound::clip(const std::string &file) {
    for (auto i = cache.begin(); i != cache.end(); ++i) if (i->first == file) { cache.splice(cache.begin(), cache, i); return cache.front().second; }
    auto d = pak.get(file);
    if (d.size() < 24 || memcmp(d.data(), "SND1", 4)) return nullptr;
    auto c = std::make_shared<Clip>();
    uint32_t h[5];
    memcpy(h, &d[4], 20);
    c->ch = h[0]; c->rate = h[1]; c->block = h[2]; c->per = h[3]; c->blocks = h[2] ? std::min<uint32_t>(h[4], (uint32_t)d.size() - 24) / h[2] : 0;
    if (c->ch < 1 || c->ch > 2 || !c->blocks || c->per > 16384) return nullptr;
    c->d.assign(d.begin() + 24, d.end());
    cache.emplace_front(file, c);
    held += c->d.size();
    while (held > 40000000 && cache.size() > 1) { held -= cache.back().second->d.size(); cache.pop_back(); }
    return c;
}
void Sound::song() {
    auto i = tracks.find(track);
    if (i == tracks.end() || i->second.empty()) return;
    auto &l = i->second;
    auto e = entries.find(l[(size_t)(any() * l.size()) % l.size()]);
    if (e == entries.end() || e->second.files.empty()) return;
    auto c = clip(e->second.files[0]);
    if (!c) return;
    Voice *v = new Voice;
    v->c = c; v->id = e->first; v->cat = cat("Music"); v->music = true; v->step = c->rate / 48000.0; v->gain = powf(10, e->second.v[0] / 20);
    v->buf.assign((size_t)(c->per + 1) * c->ch, 0);
    send({ADD, v, 0});
}
void Sound::take(const Cue &c) {
    if (c.k == Cue::MUTE || c.k == Cue::UNMUTE) {
        const int b = cat(c.id);
        if (b >= 0) { if (c.k == Cue::MUTE) mutedCats |= 1ull << b; else mutedCats &= ~(1ull << b); }
        return;
    }
    if (c.k == Cue::STOP) { if (c.handle) send({c.handle == HUSH_ALL ? HUSH : STOP, nullptr, c.handle}); return; }
    if (c.k == Cue::QUIET || c.k == Cue::MUSIC) {
        if (c.k == Cue::MUSIC && c.id == track) return;
        send({MUSIC_OUT, nullptr, 0});
        track = c.k == Cue::MUSIC ? c.id : "";
        if (c.k == Cue::MUSIC) song();
        return;
    }
    std::string id = c.id;
    int which = -1;
    size_t h = id.find('#');
    if (h != std::string::npos) { which = atoi(id.c_str() + h + 1); id.resize(h); }
    auto i = entries.find(id);
    if (i == entries.end() || i->second.files.empty()) { if (!id.empty()) unknown[id]++; return; }
    Entry &e = i->second;
    float gain = c.vol, pan = 0;
    if (c.at) {                                                 // quieter and to the side with the distance from what the player looks at
        float dx = c.x - lx, dy = c.y - ly, d = hypotf(dx, dy), near = ld * .35f, far = ld * 1.15f;
        if (d > far) return;
        if (d > near) gain *= (far - d) / (far - near);
        pan = std::max(-.8f, std::min(.8f, dx / (ld * .7f)));
    }
    double n = mixed / 48.0;
    if (n - e.last < 45) return;                                // twenty units firing in one step are one sound
    e.last = n;
    if (which < 0) { which = (int)(any() * e.files.size()) % (int)e.files.size(); if (which == e.turn && e.files.size() > 1) which = (which + 1) % (int)e.files.size(); e.turn = which; }
    auto k = clip(e.files[which % e.files.size()]);
    if (!k) return;
    Voice *v = new Voice;
    v->c = k; v->id = id; v->cat = cat(e.cat); v->handle = c.handle; v->loop = e.loop;
    v->step = k->rate / 48000.0 * pow(2, (e.p[0] + (e.p[1] - e.p[0]) * any()) / 12);
    v->gain = gain * powf(10, (e.v[0] + (e.v[1] - e.v[0]) * any()) / 20);
    v->l = cosf((pan + 1) * .7854f) * 1.4142f; v->r = sinf((pan + 1) * .7854f) * 1.4142f;
    v->buf.assign((size_t)(k->per + 1) * k->ch, 0);
    send({ADD, v, 0});
}

// ---------------------------------------------------------------- the output's side: nothing here waits or takes memory
void Sound::retire(Voice *v) {
    v->gone = true;
    if (!finished.put(v) && lives < 64) live[lives++] = v;     // the ring is full: kept as a gone voice and handed back later
}
void Sound::admit(Voice *v) {
    if (!v->music) {
        int same = 0, worst = -1, count = 0;
        float low = 1e9f;
        for (int j = 0; j < lives; j++) {
            const Voice &u = *live[j];
            if (u.gone) continue;
            count++;
            if (u.id == v->id) same++;
            if (!u.music && u.gain < low) { low = u.gain; worst = j; }
        }
        if (same >= 5) { dropped++; retire(v); return; }
        if (count >= 40) {
            if (low >= v->gain || worst < 0) { dropped++; retire(v); return; }
            live[worst]->fade = 1 / 480.f;
            if (count >= 48) { dropped++; retire(v); return; }
        }
    }
    if (lives >= 64) { dropped++; retire(v); return; }
    live[lives++] = v;
    if (!v->music) started++;
}

static const int16_t STEP[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t NEXT[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
static inline int16_t nibble(int &p, int &i, int n) {
    int s = STEP[i], d = s >> 3;
    if (n & 1) d += s >> 2;
    if (n & 2) d += s >> 1;
    if (n & 4) d += s;
    p = std::max(-32768, std::min(32767, n & 8 ? p - d : p + d));
    i = std::max(0, std::min(88, i + NEXT[n & 7]));
    return (int16_t)p;
}
bool Sound::decode(Voice &v, int b) {
    const Clip &c = *v.c;
    if (b >= c.blocks) return false;
    const uint8_t *s = c.d.data() + (size_t)b * c.block;
    int ch = c.ch, p[2], x[2];
    size_t need = (size_t)(c.per + 1) * ch;
    if (v.buf.size() != need) v.buf.assign(need, 0);
    for (int k = 0; k < ch; k++) v.buf[k] = v.at >= 0 ? v.buf[(size_t)c.per * ch + k] : 0;
    for (int k = 0; k < ch; k++) { p[k] = (int16_t)(s[k * 4] | s[k * 4 + 1] << 8); x[k] = std::min<int>(88, s[k * 4 + 2]); v.buf[ch + k] = (int16_t)p[k]; }
    s += 4 * ch;
    for (int k = 0; k < ch; k++) if (v.at < 0) v.buf[k] = v.buf[ch + k];
    if (ch == 1) for (int i = 1; i < c.per; i += 2, s++) { v.buf[1 + i] = nibble(p[0], x[0], *s & 15); if (i + 1 < c.per) v.buf[2 + i] = nibble(p[0], x[0], *s >> 4); }
    else for (int i = 1; i + 7 < c.per + 1; i += 8, s += 8) for (int k = 0; k < 2; k++) for (int j = 0; j < 4; j++) { v.buf[(1 + i + j * 2) * 2 + k] = nibble(p[k], x[k], s[k * 4 + j] & 15); v.buf[(2 + i + j * 2) * 2 + k] = nibble(p[k], x[k], s[k * 4 + j] >> 4); }
    v.at = b;
    return true;
}
void Sound::mix(int16_t *out, int frames) {
    const auto t0 = std::chrono::steady_clock::now();
    while (frames > 0) { const int n = std::min(frames, 1024); mixSome(out, n); out += n * 2; frames -= n; }
    const int us = (int)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    int was = slowest.load(std::memory_order_relaxed);
    while (us > was && !slowest.compare_exchange_weak(was, us)) {}
}
void Sound::mixSome(int16_t *out, int frames) {
    mixed += frames;
    Order o;
    while (orders.get(o)) {
        if (o.k == ADD) { admit(o.v); continue; }
        for (int j = 0; j < lives; j++) {
            Voice &v = *live[j];
            if (o.k == HUSH) v.fade = 1 / 9600.f;
            else if (o.k == STOP ? v.handle == o.handle : v.music) v.fade = o.k == STOP ? 1 / (48000 * .25f) : 1 / (48000 * 1.5f);
        }
    }
    std::fill(sum, sum + frames * 2, 0.f);
    const float tune = music, all = master;
    const uint64_t mute = mutedCats;
    for (int j = 0; j < lives; j++) {
        Voice &v = *live[j];
        if (v.gone) continue;
        if (v.at < 0 && !decode(v, 0)) { v.gone = true; continue; }
        float g = v.gain * all * (v.music ? tune : 1.f), dry = v.cat >= 0 && (mute >> v.cat & 1) ? 0.f : 1.f, gl = v.l * g * dry, gr = v.r * g * dry;
        const int per = v.c->per, ch = v.c->ch;
        for (int i = 0; i < frames; i++) {
            while (v.pos >= per) {
                v.pos -= per;
                if (!decode(v, v.at + 1)) { if (!v.loop) { v.gone = true; break; } v.at = -1; if (!decode(v, 0)) { v.gone = true; break; } }
            }
            if (v.gone) break;
            const int k = (int)v.pos;
            const float u = (float)(v.pos - k);
            if (v.fade > 0) { v.gain -= v.fade * std::max(.2f, v.gain); if (v.gain <= 0) { v.gone = true; break; } g = v.gain * all * (v.music ? tune : 1.f); gl = v.l * g * dry; gr = v.r * g * dry; }
            const int16_t *s = &v.buf[(size_t)k * ch];
            const float a = s[0] + (s[ch] - s[0]) * u, b = ch == 2 ? s[1] + (s[3] - s[1]) * u : a;
            sum[i * 2] += a * gl; sum[i * 2 + 1] += b * gr;
            v.pos += v.step;
        }
        if (v.gone && v.music && v.fade == 0) songOver = true;
    }
    int kept = 0, alive = 0;
    for (int j = 0; j < lives; j++) {
        Voice *v = live[j];
        if (v->gone && finished.put(v)) continue;               // freed by the worker
        live[kept++] = v;
        if (!v->gone) alive++;
    }
    lives = kept;
    playing = alive;
    for (int i = 0; i < frames * 2; i++) {                       // loud moments are rounded off instead of cut
        float x = sum[i] * .7f / 32768;
        if (x > .7f || x < -.7f) x = x > 0 ? .7f + .3f * tanhf((x - .7f) / .3f) : -.7f + .3f * tanhf((x + .7f) / .3f);
        out[i] = (int16_t)(x * 32767);
    }
}
