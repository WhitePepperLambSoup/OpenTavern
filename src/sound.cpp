#include "sound.h"
#include <algorithm>
#include <cmath>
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
                wake.wait_for(q, std::chrono::milliseconds(100), [this] { return quit || !todo.empty() || songOver; });
                l.swap(todo);
                busy = true;
            }
            for (auto &c : l) take(c);
            if (songOver.exchange(false)) song();
        }
    }, 2, 0x40000);
    return !entries.empty();
}
void Sound::stop() { quit = true; wake.notify_all(); if (th.joinable()) th.join(); }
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
    Voice v;
    v.c = c; v.id = e->first; v.cat = "Music"; v.music = true; v.step = c->rate / 48000.0; v.gain = powf(10, e->second.v[0] / 20);
    std::lock_guard<std::mutex> q(vm);
    voices.push_back(std::move(v));
}
void Sound::take(const Cue &c) {
    if (c.k == Cue::MUTE || c.k == Cue::UNMUTE) { std::lock_guard<std::mutex> q(vm); if (c.k == Cue::MUTE) muted.insert(c.id); else muted.erase(c.id); return; }
    if (c.k == Cue::STOP) { std::lock_guard<std::mutex> q(vm); for (auto &v : voices) if (v.handle == c.handle && c.handle) v.fade = 1 / (48000 * .25f); return; }
    if (c.k == Cue::QUIET || c.k == Cue::MUSIC) {
        { std::lock_guard<std::mutex> q(vm); if (c.k == Cue::MUSIC && c.id == track) return; for (auto &v : voices) if (v.music) v.fade = 1 / (48000 * 1.5f); }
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
    Voice v;
    v.c = k; v.id = id; v.cat = e.cat; v.handle = c.handle; v.loop = e.loop;
    v.step = k->rate / 48000.0 * pow(2, (e.p[0] + (e.p[1] - e.p[0]) * any()) / 12);
    v.gain = gain * powf(10, (e.v[0] + (e.v[1] - e.v[0]) * any()) / 20);
    v.l = cosf((pan + 1) * .7854f) * 1.4142f; v.r = sinf((pan + 1) * .7854f) * 1.4142f;
    std::lock_guard<std::mutex> q(vm);
    int same = 0, worst = -1;
    float low = 1e9f;
    for (size_t j = 0; j < voices.size(); j++) { if (voices[j].id == id) same++; if (!voices[j].music && voices[j].gain < low) { low = voices[j].gain; worst = (int)j; } }
    if (same >= 5) { dropped++; return; }
    if (voices.size() >= 40) { if (low >= v.gain || worst < 0) { dropped++; return; } voices[worst].fade = 1 / 480.f; if (voices.size() >= 48) { dropped++; return; } }
    voices.push_back(std::move(v));
    started++;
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
    mixed += frames;
    static std::vector<float> sum;
    sum.assign((size_t)frames * 2, 0);
    {
        float tune = music;
        std::lock_guard<std::mutex> q(vm);
        for (auto &v : voices) {
            if (v.at < 0 && !decode(v, 0)) { v.gone = true; continue; }
            float g = v.gain * master * (v.music ? tune : 1.f), dry = muted.count(v.cat) ? 0.f : 1.f, gl = v.l * g * dry, gr = v.r * g * dry;
            int per = v.c->per, ch = v.c->ch;
            for (int i = 0; i < frames; i++) {
                while (v.pos >= per) {
                    v.pos -= per;
                    if (!decode(v, v.at + 1)) { if (!v.loop) { v.gone = true; break; } v.at = -1; if (!decode(v, 0)) { v.gone = true; break; } }
                }
                if (v.gone) break;
                int k = (int)v.pos;
                float u = (float)(v.pos - k), f = 1;
                if (v.fade > 0) { v.gain -= v.fade * std::max(.2f, v.gain); if (v.gain <= 0) { v.gone = true; break; } g = v.gain * master * (v.music ? tune : 1.f); gl = v.l * g * dry; gr = v.r * g * dry; }
                const int16_t *s = &v.buf[(size_t)k * ch];
                float a = s[0] + (s[ch] - s[0]) * u, b = ch == 2 ? s[1] + (s[3] - s[1]) * u : a;
                sum[i * 2] += a * gl * f; sum[i * 2 + 1] += b * gr * f;
                v.pos += v.step;
            }
            if (v.gone && v.music && v.fade == 0) songOver = true;
        }
        voices.erase(std::remove_if(voices.begin(), voices.end(), [](const Voice &v) { return v.gone; }), voices.end());
        playing = (int)voices.size();
    }
    for (int i = 0; i < frames * 2; i++) {                       // loud moments are rounded off instead of cut
        float x = sum[i] * .7f / 32768;
        if (x > .7f || x < -.7f) x = x > 0 ? .7f + .3f * tanhf((x - .7f) / .3f) : -.7f + .3f * tanhf((x + .7f) / .3f);
        out[i] = (int16_t)(x * 32767);
    }
}
