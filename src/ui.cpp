// Interface drawing. Interface space is 1200 units high, as in the original.
#include "ui.h"
#include "stream.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <algorithm>
#include <cmath>
#include <cstring>

static const int ATLAS = 2048;
static const char *VS = R"(#version 330 core
layout(location=0) in vec2 p; layout(location=1) in vec2 t; layout(location=2) in vec4 c; layout(location=3) in float m;
uniform vec2 dim; out vec2 uv; out vec4 k; flat out float mode;
void main() { uv = t; k = c.bgra; mode = m; gl_Position = vec4(p.x / dim.x * 2.0 - 1.0, 1.0 - p.y / dim.y * 2.0, 0.0, 1.0); })";
static const char *FS = R"(#version 330 core
in vec2 uv; in vec4 k; flat in float mode; out vec4 o; uniform sampler2D tex;
void main() {
    if (mode > 1.5 && mode < 2.5) { o = k; return; }
    vec4 c = texture(tex, uv);
    if (mode > 0.5 && mode < 1.5) { o = vec4(k.rgb, k.a * c.r); return; }
    if (mode > 2.5) c.rgb = vec3(dot(c.rgb, vec3(0.3, 0.59, 0.11)));
    o = c * k;
})";

bool Ui::init(Pak &pk, Render &rr, std::string &err) {
    pak = &pk; r = &rr;
    if (!(prog = glProgram(VS, FS, err))) return false;
    FT_Library l;
    if (FT_Init_FreeType(&l)) { err = "font library did not start"; return false; }
    lib = l;
    pGenVertexArrays(1, &vao); pBindVertexArray(vao);
    pGenBuffers(1, &vb); pBindBuffer(GL_ARRAY_BUFFER, vb);
    for (int i = 0; i < 4; i++) pEnableVertexAttribArray(i);
    pVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(V), (void *)0);
    pVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), (void *)8);
    pVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V), (void *)16);
    pVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(V), (void *)20);
    glGenTextures(1, &atlas);
    glBindTexture(GL_TEXTURE_2D, atlas);
    std::vector<uint8_t> zero(ATLAS * ATLAS);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, ATLAS, ATLAS, 0, GL_RED, GL_UNSIGNED_BYTE, zero.data());
    for (unsigned a : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, a, GL_LINEAR);
    std::string s = pak->text("styles.tsv");
    for (size_t i = 0; i < s.size(); ) {
        size_t e = s.find('\n', i);
        if (e == std::string::npos) e = s.size();
        char n[160], f[96], a, b;
        Style st;
        unsigned c1, c2, g;
        if (sscanf(s.substr(i, e - i).c_str(), "%159[^\t]\t%95[^\t]\t%d\t%c\t%c\t%x\t%x\t%d\t%x\t%d\t%d", n, f, &st.px, &a, &b, &c1, &c2, &st.flags, &g, &st.shadow, &st.outline) == 11) {
            st.font = f; st.h = a; st.v = b; st.top = c1; st.bot = c2; st.glow = g;
            styles[n] = st;
        }
        i = e + 1;
    }
    for (const char *f : {"ugcsg00m.ttf", "simhei.ttf", "bl.ttf"}) face(f);
    return true;
}
int Ui::face(const std::string &n) {
    auto i = faceId.find(n);
    if (i != faceId.end()) return i->second;
    Face f;
    f.d = pak->get("f/" + n);
    FT_Face q;
    if (f.d.empty() || FT_New_Memory_Face((FT_Library)lib, f.d.data(), (long)f.d.size(), 0, &q)) return faceId[n] = faceId.count("ugcsg00m.ttf") ? faceId["ugcsg00m.ttf"] : 0;
    f.ft = q;
    faces.push_back(std::move(f));                          // the bytes move along with their vector, the address stays
    return faceId[n] = (int)faces.size() - 1;
}
const Ui::Glyph &Ui::glyph(int f, int px, bool bold, uint32_t cp) {
    uint64_t k = (uint64_t)cp << 32 | (uint64_t)f << 20 | (uint64_t)bold << 19 | (uint64_t)px;
    auto i = glyphs.find(k);
    if (i != glyphs.end()) return i->second;
    Glyph g{};
    for (int t : {f, face("ugcsg00m.ttf"), face("simhei.ttf"), face("bl.ttf")}) {
        FT_Face q = t < (int)faces.size() ? (FT_Face)faces[t].ft : nullptr;
        unsigned id = q ? FT_Get_Char_Index(q, cp) : 0;
        if (!id) continue;
        FT_Set_Pixel_Sizes(q, 0, px);
        if (FT_Load_Glyph(q, id, FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_LIGHT)) continue;
        if (bold) FT_Outline_Embolden(&q->glyph->outline, std::max(16, px * 64 / 28));
        FT_Render_Glyph(q->glyph, FT_RENDER_MODE_NORMAL);
        auto &b = q->glyph->bitmap;
        int w = (int)b.width, h = (int)b.rows;
        if (ax + w + 2 > ATLAS) { ax = 1; ay += ah + 2; ah = 0; }
        if (ay + h + 2 > ATLAS) {                           // full: start over
            flush();
            glyphs.clear(); ax = ay = 1; ah = 0;
        }
        glBindTexture(GL_TEXTURE_2D, atlas);
        cur = atlas;
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, b.pitch);
        if (w && h) glTexSubImage2D(GL_TEXTURE_2D, 0, ax, ay, w, h, GL_RED, GL_UNSIGNED_BYTE, b.buffer);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        const float A = (float)ATLAS;
        g = {ax / A, ay / A, (ax + w) / A, (ay + h) / A, w, h, q->glyph->bitmap_left, q->glyph->bitmap_top, q->glyph->advance.x / 64.0f, true};
        ax += w + 2; ah = std::max(ah, h);
        break;
    }
    if (!g.ok) g.adv = cp == ' ' || cp == 0x3000 ? px * .3f : 0;
    return glyphs[k] = g;
}
static std::string lower(std::string s) { for (auto &c : s) c = (char)tolower((uint8_t)c); return s; }
const Ui::Style &Ui::style(const std::string &n) {
    static const Style plain;
    auto i = styles.find(lower(n));
    return i == styles.end() ? plain : i->second;
}
unsigned Ui::image(const std::string &n) {
    auto i = img.find(n);
    if (i != img.end()) return i->second;
    std::string k = lower(n);
    for (auto &c : k) if (c == '\\') c = '/';
    size_t p = k.rfind('/');
    if (p != std::string::npos) k = k.substr(p + 1);
    if (k.find('.') != std::string::npos) k = k.substr(0, k.rfind('.'));
    unsigned id = 0;
    if (pak->has("i/" + k)) { int w, h; flush(); id = r->texture("i/" + k, &w, &h); cur = id; dim[id] = {w, h}; glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); }
    else if (!k.empty() && k != "blank") missing.insert(n);
    return img[n] = id;
}

// ---------------------------------------------------------------- quads
void Ui::begin() {
    glViewport(0, 0, W, H);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    pUseProgram(prog);
    pUniform2f(pGetUniformLocation(prog, "dim"), (float)W, (float)H);
    pUniform1i(pGetUniformLocation(prog, "tex"), 0);
    pActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, atlas);
    pBindVertexArray(vao);
    cur = atlas; curBlend = 0;
    batch.clear();
}
void Ui::flush() {
    if (batch.empty()) return;
    pBindVertexArray(vao);
    glBindTexture(GL_TEXTURE_2D, cur);
    if (curBlend == 1) glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA);
    else if (curBlend == 2 || curBlend == 4) glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    pBindBuffer(GL_ARRAY_BUFFER, vb);
    static Stream stream;
    glDrawArrays(GL_TRIANGLES, stream.put(batch.data(), batch.size() * sizeof(V), sizeof(V)), (int)batch.size());
    batch.clear();
}
void Ui::use(unsigned t, int blend) {
    if ((t && t != cur) || blend != curBlend) flush();      // plain rectangles (0) go with any texture
    if (t) cur = t;
    curBlend = blend;
}
void Ui::quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t top, uint32_t bot, float mode, float rot) {
    V q[4] = {{x, y, u0, v0, top, mode}, {x + w, y, u1, v0, top, mode}, {x, y + h, u0, v1, bot, mode}, {x + w, y + h, u1, v1, bot, mode}};
    if (rot) { float c = cosf(rot), s = sinf(rot), mx = x + w / 2, my = y + h / 2; for (auto &p : q) { float a = p.x - mx, b = p.y - my; p.x = mx + a * c - b * s; p.y = my + a * s + b * c; } }
    for (int i : {0, 1, 2, 1, 3, 2}) batch.push_back(q[i]);
}
void Ui::nine(unsigned t, float x, float y, float w, float h, float corner, uint32_t c, float v0, float v1) {
    use(t, 0);
    auto d = dim[t];
    float tw = (float)d.first, th = d.second * (v1 - v0), tc = std::min(tw, th) / 3, q = std::min(corner, std::min(w, h) / 2);
    float X[4] = {x, x + q, x + w - q, x + w}, Y[4] = {y, y + q, y + h - q, y + h}, U[4] = {0, tc / tw, 1 - tc / tw, 1}, k = tc / th * (v1 - v0), V_[4] = {v0, v0 + k, v1 - k, v1};
    for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) quad(X[i], Y[j], X[i + 1] - X[i], Y[j + 1] - Y[j], U[i], V_[j], U[i + 1], V_[j + 1], c, c, 0);
}

// A border picture of the original: eight pieces and the middle in one image, either 4 tiles wide and 8 high (corners in the first row, then top,
// bottom, left and right, the last two lying on their side, then the middle) or one row of ten tiles (corners, left, right, top and bottom standing, middle).
void Ui::frame(unsigned t, float x, float y, float w, float h, uint32_t c, float v0, float v1) {
    auto d = dim[t];
    float tw = (float)d.first, th = d.second * (v1 - v0);
    bool tall = fabsf(th - tw * 2) < 2, row = fabsf(tw - th * 10) < 2;
    if (!tall && !row) { nine(t, x, y, w, h, std::min(std::min(tw, th) / 3 * S, std::min(w, h) / 2), c, v0, v1); return; }
    use(t, 0);
    float px = tall ? tw / 4 : th, q = std::min(px * S, std::min(w, h) / 2), e = .5f;       // a tile in the picture and on the screen
    auto piece = [&](float X, float Y, float A, float B, float a0, float b0, float a1, float b1, bool turned) {        // turned: the outer side is at the top (tall) or left (row) of the tile
        if (A <= 0 || B <= 0) return;
        float u0 = (a0 + e) / tw, u1 = (a1 - e) / tw, p0 = v0 + (b0 + e) / th * (v1 - v0), p1 = v0 + (b1 - e) / th * (v1 - v0);
        V k[4] = {{X, Y, u0, p0, c, 0}, {X + A, Y, turned ? u0 : u1, turned ? p1 : p0, c, 0}, {X, Y + B, turned ? u1 : u0, turned ? p0 : p1, c, 0}, {X + A, Y + B, u1, p1, c, 0}};
        for (int i : {0, 1, 2, 1, 3, 2}) batch.push_back(k[i]);
    };
    for (int i = 0; i < 4; i++) piece(i & 1 ? x + w - q : x, i & 2 ? y + h - q : y, q, q, i * px, 0, (i + 1) * px, px, false);
    if (tall) {
        piece(x + q, y, w - 2 * q, q, 0, px, 4 * px, 2 * px, false);
        piece(x + q, y + h - q, w - 2 * q, q, 0, 2 * px, 4 * px, 3 * px, false);
        piece(x, y + q, q, h - 2 * q, 0, 3 * px, 4 * px, 4 * px, true);
        piece(x + w - q, y + q, q, h - 2 * q, 0, 4 * px, 4 * px, 5 * px, true);
        piece(x + q, y + q, w - 2 * q, h - 2 * q, 0, 5 * px, px, 6 * px, false);
    } else {
        piece(x, y + q, q, h - 2 * q, 4 * px, 0, 5 * px, px, false);
        piece(x + w - q, y + q, q, h - 2 * q, 5 * px, 0, 6 * px, px, false);
        piece(x + q, y, w - 2 * q, q, 6 * px, 0, 7 * px, px, true);
        piece(x + q, y + h - q, w - 2 * q, q, 7 * px, 0, 8 * px, px, true);
        piece(x + q, y + q, w - 2 * q, h - 2 * q, 8 * px, 0, 9 * px, px, false);
    }
}

// A picture with ends: the two ends side by side in the upper half, the middle in the lower half.
void Ui::cap(unsigned t, float x, float y, float w, float h, uint32_t c, float v0, float v1, float grey, int blend) {
    auto d = dim[t];
    float half = d.second * (v1 - v0) / 2, m = (v0 + v1) / 2, p = .5f / d.second, e = std::min(w / 2, h * d.first / 2 / std::max(1.f, half));
    use(t, blend);
    quad(x, y, e, h, 0, v0 + p, .5f, m - p, c, c, grey); quad(x + e, y, w - 2 * e, h, 0, m + p, std::min(1.f, (w - 2 * e) * half / std::max(1.f, h * d.first)), v1 - p, c, c, grey); quad(x + w - e, y, e, h, .5f, v0 + p, 1, m - p, c, c, grey);
}

// ---------------------------------------------------------------- text
static uint32_t utf8(const std::string &s, size_t &i) {
    uint8_t c = (uint8_t)s[i++];
    if (c < 0x80) return c;
    int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t v = n ? c & (0x3F >> n) : '?';
    while (n-- && i < s.size() && ((uint8_t)s[i] & 0xC0) == 0x80) v = v << 6 | ((uint8_t)s[i++] & 0x3F);
    return v;
}
static std::string attr(const std::string &tag, const char *k) {
    std::string t = lower(tag), q = std::string(k) + "=\"";
    size_t p = t.find(q);
    if (p == std::string::npos) return "";
    p += q.size();
    size_t e = tag.find('"', p);
    return e == std::string::npos ? "" : tag.substr(p, e - p);
}
Ui::Layout &Ui::layout(const std::string &t, const Style &st0, uint32_t color, float px0, float width) {
    char kb[64];
    snprintf(kb, sizeof kb, "|%p|%x|%.1f|%.0f", (const void *)&st0, color, px0, width);
    std::string key = t + kb;
    auto known = layouts.find(key);
    if (known != layouts.end()) return known->second;
    if (layouts.size() > 1500) layouts.clear();
    Layout &L = layouts[key];
    struct Mode { const Style *st; uint32_t top, bot; float px; };
    Mode m{&st0, color ? color : st0.top, color ? color : st0.bot, px0};
    std::vector<Mode> stack;
    L.l.push_back({});
    float x = 0;
    int lastBreak = -1;
    auto newline = [&] { L.l.back().w = x; L.l.push_back({}); x = 0; lastBreak = -1; };
    auto put = [&](Item it) {
        auto *ln = &L.l.back();
        ln->h = std::max(ln->h, it.img ? it.ih * 1.05f : it.px * 1.18f);
        if (x + it.w > width + 1 && !ln->it.empty() && it.cp != ' ') {                     // too long: break before this word, or right here
            if (lastBreak > 0 && it.cp < 0x2E80) {
                std::vector<Item> rest(ln->it.begin() + lastBreak, ln->it.end());
                float cut = rest.empty() ? x : rest[0].x;
                ln->it.resize(lastBreak);
                float hh = ln->h, xx = x;
                x = cut;
                newline();
                ln = &L.l.back();
                ln->h = hh;
                for (auto &q : rest) { q.x -= cut; ln->it.push_back(q); }
                x = xx - cut;
            } else { float hh = ln->h; newline(); ln = &L.l.back(); ln->h = hh; }
        }
        it.x = x; x += it.w;
        ln->it.push_back(it);
        if (it.cp == ' ' || it.cp >= 0x2E80 || it.img) lastBreak = (int)ln->it.size();
    };
    for (size_t i = 0; i < t.size(); ) {
        if (t[i] == '\\' && i + 1 < t.size() && t[i + 1] == 'n') { L.l.back().h = std::max(L.l.back().h, m.px * 1.18f); newline(); i += 2; continue; }
        if (t[i] == '\n') { L.l.back().h = std::max(L.l.back().h, m.px * 1.18f); newline(); i++; continue; }
        if (t[i] == '\r') { i++; continue; }
        if (t[i] == '<') {
            size_t e = t.find('>', i);
            if (e != std::string::npos) {
                std::string g = t.substr(i + 1, e - i - 1);
                char c = (char)tolower((uint8_t)g[0]), c2 = g.size() > 1 ? g[1] : 0;
                bool tag = true;
                if (c == 'n' && (c2 == '/' || c2 == ' ' || !c2)) { L.l.back().h = std::max(L.l.back().h, m.px * 1.18f); newline(); }
                else if (c == 'c' && c2 == ' ') {
                    stack.push_back(m);
                    std::string v = attr(g, "val");
                    if (v.size() >= 6 && v[0] != '#') { m.top = 0xFF000000 | (uint32_t)strtoul(v.substr(0, 6).c_str(), nullptr, 16); size_t d = v.find('-'); m.bot = d != std::string::npos && v.size() >= d + 7 ? 0xFF000000 | (uint32_t)strtoul(v.c_str() + d + 1, nullptr, 16) : m.top;
                        if (!(m.top & 0xFFFFFF)) { m.top = m.st->top; m.bot = m.st->bot; } }        // black means "as the style says"
                }
                else if (c == 's' && c2 == ' ') { stack.push_back(m); const Style &q = style(attr(g, "val")); m.st = &q; m.top = q.top; m.bot = q.bot; m.px = px0 / std::max(1, st0.px) * q.px; }
                else if (c == '/' && (c2 == 'c' || c2 == 's' || c2 == 'C' || c2 == 'S')) { if (!stack.empty()) { m = stack.back(); stack.pop_back(); } }
                else if (lower(g.substr(0, 3)) == "img") {
                    unsigned id = image(attr(g, "path"));
                    if (id) { Item it{}; it.img = id; it.ih = (float)atof(attr(g, "height").c_str()) * S; it.iw = (float)atof(attr(g, "width").c_str()) * S; if (it.ih <= 0) it.ih = m.px; if (it.iw <= 0) it.iw = it.ih; it.w = it.iw; it.top = 0xFFFFFFFF; put(it); }
                }
                else if (!isalpha((uint8_t)c) && c != '/') tag = false;
                if (tag) { i = e + 1; continue; }
            }
        }
        uint32_t cp = utf8(t, i);
        if ((m.st->flags & 16) && cp < 128) cp = (uint32_t)toupper((int)cp);
        Item it{};
        it.cp = cp; it.font = face(m.st->font) | ((m.st->flags & 1) << 8); it.px = std::max(8, (int)(m.px + .5f)); it.top = m.top; it.bot = m.bot;
        it.w = glyph(it.font & 255, it.px, it.font >> 8, cp).adv;
        put(it);
    }
    L.l.back().w = x;
    for (auto &l : L.l) { if (l.h <= 0) l.h = px0 * 1.18f; L.w = std::max(L.w, l.w); L.h += l.h; }
    return L;
}
static uint32_t fade(uint32_t c, float a) { return (c & 0xFFFFFF) | (uint32_t)((c >> 24) * std::min(1.f, std::max(0.f, a)) + .5f) << 24; }
void Ui::text(const std::string &t, const Style &st, uint32_t color, float x, float y, float w, float h, float alpha, float px) {
    if (t.empty() || alpha <= .004f) return;
    Layout &L = layout(t, st, color, px, w > 2 ? w : 1e9f);
    float ty = y + (h <= 2 || st.v == 't' ? 0 : st.v == 'b' ? h - L.h : (h - L.h) / 2);
    bool line = st.outline > 0 || (st.flags & 8), glow = (st.flags & 2) && (st.glow >> 24);
    float d = std::max(1.f, px / 22);
    auto pass = [&](float ox, float oy, uint32_t tint) {
        float yy = ty;
        for (auto &l : L.l) {
            float xx = x + (w <= 2 || st.h == 'l' ? 0 : st.h == 'r' ? w - l.w : (w - l.w) / 2), base = yy + l.h * .8f;
            for (auto &i : l.it) {
                if (i.img) { if (!tint) { use(i.img, 0); quad(xx + i.x, yy + (l.h - i.ih) / 2, i.iw, i.ih, 0, 0, 1, 1, fade(i.top, alpha), fade(i.top, alpha), 0); } continue; }
                const Glyph g = glyph(i.font & 255, i.px, i.font >> 8, i.cp);
                if (!g.w) continue;
                use(atlas, 0);
                uint32_t a = fade(tint ? tint : i.top, alpha), b = fade(tint ? tint : i.bot, alpha);
                quad(floorf(xx + i.x + g.l + .5f) + ox, floorf(base - g.t + .5f) + oy, (float)g.w, (float)g.h, g.u0, g.v0, g.u1, g.v1, a, b, 1);
            }
            yy += l.h;
        }
    };
    if (glow) for (int k = 0; k < 8; k++) pass(cosf(k * .7854f) * d * 1.8f, sinf(k * .7854f) * d * 1.8f, fade(st.glow, .28f));
    if (line) for (int k = 0; k < 8; k++) pass(cosf(k * .7854f) * d, sinf(k * .7854f) * d, 0xFF000000);
    else if (!glow) pass(d, d, 0xB0000000);
    pass(0, 0, 0);
}

// ---------------------------------------------------------------- the whole picture
int Ui::hit(float x, float y, float reach) const {
    for (size_t i = boxes.size(); i--; ) { auto &b = boxes[i]; if (b.button && x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h) return b.control; }
    int best = 0;
    for (auto &b : boxes) if (b.button && b.w > 2 && b.h > 2) {             // not on one: the closest within reach
        float q = hypotf(std::max(0.f, std::max(b.x - x, x - b.x - b.w)), std::max(0.f, std::max(b.y - y, y - b.y - b.h)));
        if (q < reach) { reach = q; best = b.control; }
    }
    return best;
}
bool Ui::tipAt(float x, float y) const {
    for (size_t i = boxes.size(); i--; ) { auto &b = boxes[i]; if (x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h && b.tip) return true; }
    return false;
}
void Ui::bars(const Scene &s) {
    float px = H / 1080.0f;
    const bool war = side[0].owner && side[1].owner;
    for (auto &u : r->units()) {
        if (u.anim == 'd' || u.look < 0 || u.noDraw || u.lifeMax <= 0 || u.owner <= 0 || u.owner >= 15) continue;
        if (!u.selected && (!war || u.safe) && u.life >= u.lifeMax - .5f && u.shield >= u.shieldMax - .5f) continue;      // in a fight everybody shows what they have left
        float x, y, w = std::min(130.f * px, std::max(34.f * px, u.radius * 2.3f * r->perUnit())), hh = 7 * px;
        if (!r->project(u.x, u.y, r->height(u.x, u.y) + u.h + r->bodyHeight(u) + .25f, x, y) || x < -w || x > W + w || y < -20 || y > H + 20) continue;
        x -= w / 2; y -= hh * 2;
        auto bar = [&](float part, uint32_t c) {
            part = std::min(1.f, std::max(0.f, part));
            rect(x - px, y - px, w + 2 * px, hh, 0xE0000000);
            rect(x, y, w * part, hh - 2 * px, c);
            int n = std::max(2, (int)(w / ((small() ? 16 : 9) * px)));
            for (int i = 1; i < n; i++) rect(x + w * i / n, y, std::max(1.f, px), hh - 2 * px, 0xC0000000);
            y += hh - px;
        };
        if (u.shieldMax > 0) bar(u.shield / u.shieldMax, 0xFF3C8CFF);
        float q = u.life / u.lifeMax;
        bar(q, q > .66f ? 0xFF18C818 : q > .33f ? 0xFFE8D020 : 0xFFE02818);
        if (u.selected && u.energyMax > 0) bar(u.energy / u.energyMax, 0xFFB048E0);
    }
}
// The two armies in sight, and what is left of them: a bar for each under the faces at the top, both to the same measure.
void Ui::armies(const Scene &s) {
    float sum[16] = {}, mid[16] = {};
    int count[16] = {};
    if (s.world && s.fade < .5f) for (auto &u : r->units()) {
        if (u.anim == 'd' || u.look < 0 || u.safe || u.lifeMax <= 0 || u.owner <= 0 || u.owner >= 15 || hypotf(u.x - s.cx, u.y - s.cy) > 32) continue;
        sum[u.owner] += u.life + u.shield; mid[u.owner] += u.x; count[u.owner]++;
    }
    int a = 0, b = 0;                                                     // the two largest
    for (int p = 1; p < 15; p++) if (sum[p] > 0) { if (!a || sum[p] > sum[a]) { b = a; a = p; } else if (!b || sum[p] > sum[b]) b = p; }
    auto in = [&](int p) { return !p || p == side[0].owner || p == side[1].owner; };
    if (a && b && (!in(a) || !in(b) || !side[0].owner)) {                  // another fight
        if (mid[a] / count[a] > mid[b] / count[b]) std::swap(a, b);
        side[0] = {a, 0, 0}; side[1] = {b, 0, 0};
    } else if (a && b) bothAt = s.t;
    else if (!in(a) || (!a && !b) || s.t < bothAt || s.t - bothAt > 6000) { side[0] = side[1] = {}; bothAt = s.t; }
    if (a && b) bothAt = s.t;
    for (auto &u : s.ui) if (u.type == 2 && u.y < 60 && u.image.find("ui_avatar_frame") != std::string::npos) {      // the faces say who is on which side
        size_t n = u.tip.find("电脑 ");
        int p = n != std::string::npos ? atoi(u.tip.c_str() + n + strlen("电脑 ")) : u.tip.find(">玩家<") != std::string::npos ? s.human : 0, at = u.x + u.w / 2 > W / S / 2;
        if (p && side[1 - at].owner == p) std::swap(side[0], side[1]);
    }
    for (auto &q : side) { q.now = sum[q.owner]; q.most = std::max(q.most, q.now); }
    if (!side[0].owner) return;
    const float k = small() ? 1.2f : 1, full = std::max(1.f, std::max(side[0].most, side[1].most)), w = 190 * k * S, h = 13 * k * S, y = 86 * k * S, c = W / 2.f;
    const Style &f = style("triggercontrollabel");
    for (int i = 0; i < 2; i++) {
        float x = i ? c + 5 * S : c - 5 * S - w, part = w * std::min(1.f, side[i].now / full);
        bool mine = side[i].owner == s.human, other = side[1 - i].owner == s.human;
        uint32_t col = mine ? 0xFF28C838 : other ? 0xFFE03828 : i ? 0xFFF09020 : 0xFF3890F0;
        rect(x - 2 * S, y - 2 * S, w + 4 * S, h + 4 * S, 0xD0000000);
        rect(i ? x : x + w - part, y, part, h, col);
        Style st = f;
        st.h = i ? 'l' : 'r'; st.v = 't'; st.px = 24; st.outline = 2; st.flags |= 1;
        static Style keep[2];
        keep[i] = st;
        text(std::to_string((int)(side[i].now + .5f)), keep[i], 0xFFFFFFFF, x, y + h + 2 * S, w, 30 * k * S, 1, 24 * k * S);
    }
}
// Parts without a style of their own get the one the game's dialog templates name.
const Ui::Style &Ui::styleOf(const SUi &u) { return style(!u.style.empty() ? u.style : u.type == 3 ? "gluebutton" : u.type == 6 ? "standardpulldown" : u.type == 9 ? "glueeditbox" : "triggercontrollabel"); }
// With the pad in hand the letters on the buttons name the pad's keys.
std::string Ui::marked(const std::string &t) const {
    static const std::pair<const char *, const char *> k[] = {{"[E]", "[X]"}, {"[V]", "[Y]"}, {"[S]", "[ZL]"}, {"[G]", "[ZR]"}, {"[R]", "[R]"}, {"[C]", "[－]"}, {"[W]", "[L]"}, {"[Z]", "[＋]"}, {"[Q]", "[B]"}};
    if (marks && t == "Q") return "B";
    if (marks) { size_t p = t.find("A/D键"); if (p != std::string::npos) return t.substr(0, p) + "L/R键" + t.substr(p + strlen("A/D键")); }
    if (marks) for (auto &q : k) { size_t p = t.find(q.first); if (p != std::string::npos) return t.substr(0, p) + q.second + t.substr(p + 3); }
    return t;
}
// The original's letters are 10 to 14 pixels high on a 720 line screen. There they grow into the room the layout leaves, all of one style
// in a dialog alike, and never out of their box or onto a neighbour.
void Ui::grow(const Scene &s) {
    if (!small()) { grown.clear(); sized = 0; return; }
    uint64_t sig = (uint64_t)H + marks;
    for (auto &u : s.ui) if (!u.text.empty()) sig = (sig ^ std::hash<std::string>()(u.text) ^ (uint64_t)u.control << 40) * 1099511628211ull;
    if (sig == sized) return;
    sized = sig; grown.clear();
    struct R { float a, b, c, d, lines; };
    auto cover = [&](const SUi &u, float k) {
        const Style &st = styleOf(u);
        float w = u.w * S, h = u.h * S, x = u.x * S, y = u.y * S;
        Layout &L = layout(marked(u.text), st, 0, st.px * S * k * u.zoom, w > 2 ? w : 1e9f);
        if (w > 2) x += st.h == 'r' ? w - L.w : st.h == 'l' ? 0 : (w - L.w) / 2;
        if (h > 2) y += st.v == 't' ? 0 : st.v == 'b' ? h - L.h : (h - L.h) / 2;
        return R{x, y, x + L.w, y + L.h, L.h / k};
    };
    auto meet = [](const R &p, const R &q) { return std::max(0.f, std::min(p.c, q.c) - std::max(p.a, q.a)) * std::max(0.f, std::min(p.d, q.d) - std::max(p.b, q.b)); };      // how much they cover of each other
    std::vector<R> at;
    for (auto &u : s.ui) at.push_back(!u.text.empty() && u.image.empty() && u.type != 9 ? cover(u, 1) : R{u.x * S, u.y * S, (u.x + u.w) * S, (u.y + u.h) * S, 0});
    for (size_t i = 0; i < s.ui.size(); i++) {
        auto &u = s.ui[i];
        if (u.text.empty() || u.type == 9) continue;
        float &k = grown.emplace(std::to_string(u.owner) + " " + u.style, 1.4f).first->second;
        const R was = u.image.empty() ? at[i] : cover(u, 1);
        for (; k > 1.01f; k -= .1f) {
            R n = cover(u, k);
            bool ok = (u.w <= 2 || n.c - n.a <= std::max(u.w * S, was.c - was.a) + 1) && (u.h <= 2 || n.d - n.b <= std::max(u.h * S, was.d - was.b) + 1) && (n.lines <= was.lines * 1.1f || was.lines > styleOf(u).px * S * u.zoom * 1.5f || (was.c - was.a) * k > u.w * S * 1.25f);      // one line stays one line, or breaks well
            for (size_t j = 0; ok && j < s.ui.size(); j++) {
                auto &v = s.ui[j];
                if (j == i || v.owner != u.owner || v.alpha < .05f || (v.text.empty() && (v.image.empty() || v.image.find("blank") != std::string::npos))) continue;
                R o = at[j];
                if (o.lines > 0) { float g = (o.d - o.b) * (k - 1) / 2; o.b -= g; o.d += g; }                        // that text grows too
                auto in = [&](const R &p, float m) { return o.a <= p.a - m && o.b <= p.b - m && o.c >= p.c + m && o.d >= p.d + m; };
                ok = in(was, -2) ? in(n, in(was, 12 * S) ? 12 * S : -2) : meet(o, n) <= meet(at[j], was) * k * k * 1.05f + 4;                          // inside what is behind it, off what is beside it
            }
            if (ok) break;
        }
        k = std::max(k, 1.f);
    }
}
// The entries of a list, below it or where there is room.
void Ui::list(const SUi &u, float mx, float my, bool pointer) {
    float rowH = 27 * S * (small() ? 1.7f : 1), in = 10 * S, x = u.x * S, w = u.w * S;
    int n = (int)u.items.size();
    rowH = std::min(rowH, (H - 2 * in - 4) / std::max(1, n) - S);
    float h = n * (rowH + S) + 2 * in, y = (u.y + u.h) * S;
    if (y + h > H) y = u.y * S - h;
    if (y < 0) { y = std::max(0.f, (H - h) / 2); x = x + 2 * w < W ? x + w : x - w; }
    if (unsigned t = image("standardpulldownmenu")) nine(t, x, y, w, h, 16 * S, 0xFFFFFFFF); else rect(x, y, w, h, 0xF0081420);
    const Style &st = style("standardpulldownmenu");
    for (int i = 0; i < n; i++) {
        float ry = y + in + i * (rowH + S);
        bool over = pointer && mx >= x && mx < x + w && my >= ry && my < ry + rowH;
        if (unsigned t = over || i + 1 == u.chosen ? image("standardpulldownmenuselected") : 0) nine(t, x + in, ry, w - 2 * in, rowH, 8 * S, over ? 0xFFFFFFFF : 0xAFFFFFFF);
        text(u.items[i], st, over || i + 1 == u.chosen ? 0xFFFFFFFF : 0, x + in + 10 * S, ry + S, w - 2 * in - 20 * S, rowH, 1, std::min(rowH * .75f, st.px * S * (small() ? 1.4f : 1)));
        boxes.push_back({-(i + 1), x, ry, w, rowH, true, false, 0});
    }
}
// Where the game puts its messages: chat and subtitles above the middle of the lower edge, errors in red at the left, orders at the top, warnings large in the middle.
void Ui::messages(const Scene &s) {
    static const struct { const char *style; float x, w, top, bottom; int most; float stay, fade; bool mid; } area[] = {
        {"chatdisplay", 720, 720, 0, 820, 16, 15, 3, true}, {"errordisplay", 10, 550, 0, 713, 4, 7, 4, false}, {"directivedisplay", 550, 550, 170, 0, 1, 15, 2, true},
        {"objectivedisplay", 10, 550, 50, 0, 1, 15, 2, false}, {"warningdisplay", 1000, 1000, 0, 550, 4, 15, 5, true}};
    float k = small() ? 1.25f : 1;
    for (int z = 0; z < 5; z++) {
        auto &q = area[z];
        const Style &st = style(q.style);
        float w = q.w * S * k, x = q.mid ? (W - w) / 2 : q.x * S, y = q.top > 0 ? q.top * S : q.bottom * S;
        int n = 0;
        for (size_t i = s.msgs.size(); i-- && n < q.most; ) {
            int a = s.msgs[i].area, to = a == 4 ? 1 : a == 3 ? 2 : a == 2 ? 3 : a == 8 ? 4 : 0;
            float age = (s.t - s.msgs[i].at) / 1000.0f;
            if (to != z || age > q.stay) continue;
            n++;
            Layout &L = layout(s.msgs[i].text, st, 0, st.px * S * k, w);
            if (q.top <= 0) y -= L.h;
            if (z == 0 && y < (820 - 300 * (small() ? 1.2f : 1)) * S) break;                // the box of the original is 300 high
            text(s.msgs[i].text, st, 0, x, y, w, L.h, std::min(1.f, (q.stay - age) / q.fade), st.px * S * k);
        }
    }
}
void Ui::draw(const Scene &s, float mx, float my, bool pointer, int w, int h, double ms, bool drawCursor) {
    W = w; H = h; S = H / 1200.0f;
    begin();
    boxes.clear();
    cross = 0; quit = watch = false;
    if (s.world) bars(s);
    armies(s);
    if (s.fade > .002f) rect(0, 0, (float)W, (float)H, fade(0xFF000000, s.fade));          // the world goes dark, the map's dialogs stay readable on it
    const SUi *under = nullptr;
    struct Nudge { int owner; float dx, dy; };
    std::vector<Nudge> nudge;                                                             // cards that would reach over the edge of the screen
    for (size_t i = 0, j; i < s.ui.size(); i = j) {
        float l = 1e9f, t = 1e9f, g = -1e9f, b = -1e9f, ux, uy;
        for (j = i; j < s.ui.size() && s.ui[j].owner == s.ui[i].owner; j++) { auto &u = s.ui[j]; l = std::min(l, u.x); t = std::min(t, u.y); g = std::max(g, u.x + u.w); b = std::max(b, u.y + u.h); }
        if (!s.ui[i].unit || g - l < 300 || s.ui[i].zoom <= 1 || !s.world || !r->anchor(s.ui[i].unit, ux, uy)) continue;
        auto off = [](float a, float b, float from, float to) { return a < from ? from - a : b > to ? to - b : 0; };
        nudge.push_back({s.ui[i].owner, off(ux + l * S, ux + g * S, 320 * S, W - 8 * S), off(uy + t * S, uy + b * S, 200 * S, H - 84 * S)});      // clear of the faces at the top and the buttons in the lower corner
    }
    auto place = [&](const SUi &u, float &x, float &y) {
        float ux, uy;
        if (!s.world || !r->anchor(u.unit, ux, uy)) return false;
        x += ux; y += uy;
        for (auto &n : nudge) if (n.owner == u.owner) { x += n.dx; y += n.dy; }
        return true;
    };
    for (auto &u : s.ui) {
        float x = u.x * S, y = u.y * S, bw = u.w * S, bh = u.h * S;
        if (u.unit && !place(u, x, y)) continue;
        if (x > W || y > H || x + bw < 0 || y + bh < 0) { if (bw > 2 && bh > 2) continue; }
        bool button = u.type >= 3 && u.type <= 6 && u.enabled, over = pointer && mx >= x && my >= y && mx < x + bw && my < y + bh;
        if (u.alpha > .5f && (u.text == "Q" || u.text.find("[Q]") != std::string::npos)) quit = true;
        if (u.alpha > .5f && u.text.find("A/D键") != std::string::npos) { watch = true; watchX = x + bw / 2; watchY = y + bh / 2; }
        if (u.type != 100 && u.type != 12) { boxes.push_back({u.control, x, y, bw, bh, button, !u.tip.empty(), u.type}); if (over && (button || !u.tip.empty())) under = &u; if (button && u.image.find("button_x_") != std::string::npos) cross = u.control; }
    }
    if (open || menu || ending) under = nullptr;
    grow(s);
    const SUi *shown = nullptr;
    auto life = [&](const SUi &u) {                                                       // the life of every player as a number: the bar in the picture is a few pixels high
        const float full = u.h / u.zoom, edge = full > 125 ? 13.f : 11.f;                // the map draws the bar this much wider than the life is
        const int life = (int)((u.w / u.zoom - edge) / (full - 2 * edge) * 100 + .5f);
        static Style n;
        n = style("triggercontrollabel"); n.h = 'c'; n.v = 't'; n.outline = 2; n.flags |= 1;
        text(std::to_string(life), n, life > 66 ? 0xFF50F060 : life > 33 ? 0xFFFFE040 : 0xFFFF6050, u.x * S, (u.y + u.h * .97f) * S, u.h * S, 40 * S, u.alpha, 27 * S * u.zoom);
    };
    int hov = under ? under->control : 0;
    if (hov != hoverId) { hoverId = hov; hoverAt = ms; }
    for (auto &u : s.ui) {
        float x = u.x * S, y = u.y * S, bw = u.w * S, bh = u.h * S;
        if (u.unit && !place(u, x, y)) continue;
        if (u.type == 100) { if (unsigned t = image("standardgametooltip")) frame(t, x, y, bw, bh, fade(0xFFFFFFFF, u.alpha)); continue; }
        bool over = u.control && u.control == hov;
        const std::string &pic = over && !u.hover.empty() ? u.hover : u.image;
        uint32_t c = u.color, col = c ? (c >> 8) | (c & 255) << 24 : 0xFFFFFFFF;      // red, green, blue, alpha -> alpha first
        float a = u.alpha * (u.type == 3 && !u.enabled ? .6f : 1);
        if (!pic.empty() && bw >= 1 && bh >= 1) {
            if (unsigned t = image(pic)) {
                auto d = dim[t];
                uint32_t k = fade(u.type == 2 ? col : 0xFFFFFFFF, a);
                float grey = u.grey ? 3.f : 0.f, v0 = 0, v1 = 1;
                if (u.type == 3) { bool down = pressed == u.control; v0 = down ? .5f : 0; v1 = v0 + .5f; d.second /= 2; }
                if ((u.imageType == 2 || u.imageType == 3)) frame(t, x, y, bw, bh, k, v0, v1);
                else if (u.imageType == 5) nine(t, x, y, bw, bh, std::min(bw, bh) / 3, k, v0, v1);
                else if (u.imageType == 4) cap(t, x, y, bw, bh, k, v0, v1, grey, u.blend);
                else { use(t, u.blend); quad(x, y, bw, bh, 0, v0, u.tiled ? bw / S / u.zoom / std::max(1, d.first) : 1, u.tiled ? bh / S / u.zoom / std::max(1, d.second) : v1, k, k, grey, u.rot * 3.14159265f / 180); }
                if (over && u.hover.empty() && u.type == 3) { use(t, 4); quad(x, y, bw, bh, 0, v0, 1, v1, fade(0x50FFFFFF, a), fade(0x50FFFFFF, a), 0); }
            }
        } else if (u.type == 3 && bw > 8 && u.text.size()) {
            if (unsigned t = image(over ? "standardgluebuttonhover" : "standardgluebuttonnormal")) { float v = pressed == u.control ? .5f : 0; frame(t, x, y, bw, bh, fade(0xFFFFFFFF, a), v, v + .5f); }
        }
        if (u.type == 7 && pic.empty()) { rect(x, y, bw, bh, fade(0xC0000000, a)); rect(x, y, bw * std::min(1.f, std::max(0.f, u.value)), bh, fade(col, a)); }
        if (u.type == 6) {                                                                // a list that folds out
            bool down = pressed == u.control || open == u.control;
            float v = down ? .5f : 0;
            uint32_t k = fade(0xFFFFFFFF, a);
            if (unsigned t = image(over ? "standardpulldownhover" : "standardpulldown")) cap(t, x, y, bw, bh, k, v, v + .5f);
            if (unsigned t = image(over ? "standardpulldownarrowhover" : "standardpulldownarrow")) { use(t, 0); quad(x + bw - 50 * S, y + bh / 2 - 9.5f * S, 25 * S, 19 * S, 0, v, 1, v + .5f, k, k, 0); }
            if (u.chosen >= 1 && u.chosen <= (int)u.items.size()) { const Style &st = styleOf(u); text(u.items[u.chosen - 1], st, 0, x + 20 * S, y + 2 * S, bw - 72 * S, bh, a, st.px * S * (small() ? 1.3f : 1) * u.zoom); }
            if (open == u.control) shown = &u;
            continue;
        }
        if (u.type == 9) {                                                                // a line to type in: only shown here; the game has no picture for its frame
            const Style &st = styleOf(u);
            text(u.text, st, 0, x + 12 * S, y, 1e6f, bh, a, st.px * S * u.zoom);
            continue;
        }
        if (!u.text.empty()) {
            const Style &st = styleOf(u);
            uint32_t tc = !c || !(c >> 8) ? 0 : col;                                      // black means "as the style says"
            auto g = grown.find(std::to_string(u.owner) + " " + u.style);
            text(marked(u.text), st, u.type == 2 ? 0 : tc, x, y, bw, bh, a, st.px * S * u.zoom * (g == grown.end() ? 1 : g->second));
        }
        if (u.type == 2 && bh > 20 * S && u.image.find("ui_avatar_health_bar_2_") != std::string::npos) life(u);
    }
    static const Style note;
    for (auto &t : s.tags) { float x, y; if (s.world && r->project(t.x, t.y, r->height(t.x, t.y) + t.h + 1, x, y)) { Style st = note; st.h = 'c'; static Style keep; keep = st; text(t.text, keep, 0, x - 200 * S, y - 16 * S, 400 * S, 32 * S, 1, 26 * S); } }
    messages(s);
    if (open && !shown) open = 0;
    if (shown) list(*shown, mx, my, pointer);
    if (ending) finish(s, mx, my, pointer);
    else if (menu) page(mx, my, pointer);
    else if (small() && s.world && padHelp) {                                             // a finger's way to that page
        float q = 72 * S, x = W - q - 10 * S, y = 92 * S;
        rect(x, y, q, q, 0x70081420);
        for (int i = 0; i < 3; i++) rect(x + q * .24f, y + q * (.28f + .2f * i), q * .52f, std::max(1.f, 4 * S), 0xB0A8D8FF);
        boxes.push_back({PAGE, x - 8 * S, y - 8 * S, q + 16 * S, q + 16 * S, true, false, 3});
        if (watch) for (int i = 0; i < 2; i++) {                                          // and to the keys A and D
            static const Style *st = nullptr;
            static Style own;
            if (!st) { own.h = 'c'; own.v = 'm'; st = &own; }
            float g = 84 * S, bx = watchX + (i ? 400 : -400) * S - g / 2, by = watchY - g / 2;
            if (unsigned t = image("standardgluebuttonnormal")) frame(t, bx, by, g, g, 0xFFFFFFFF, 0, .5f);
            text(i ? ">" : "<", *st, 0xFFFFFFFF, bx, by, g, g, 1, 40 * S);
            boxes.push_back({PAGE + (i ? 16 : 13), bx, by, g, g, true, false, 3});
        }
    }
    if (under && !under->tip.empty() && ms - hoverAt > 120) {                             // the game's own: 450 wide, 15 around, pale green for this console
        const Style &tip = style("standardtooltip_terr");
        float k = small() ? 1.3f : 1, px = tip.px * S * k, in = 15 * S;
        Layout &L = layout(under->tip, tip, 0, px, 450 * S * k);
        float pw = std::min(L.w, 450 * S * k) + 2 * in, ph = L.h + 2 * in, x = mx + 22 * S, y = my - ph - 14 * S;
        if (x + pw > W - 6) x = std::max(6.f, mx - pw - 14 * S);
        if (y < 6) y = std::min(H - ph - 6, my + 26 * S);
        if (y < 6) y = 6;
        if (unsigned t = image("standardgametooltip")) frame(t, x, y, pw, ph, 0xFFFFFFFF); else rect(x, y, pw, ph, 0xE8050A10);
        text(under->tip, tip, 0, x + in, y + in, 452 * S * k, 0, 1, px);
    }
    if (drawCursor) {
        float q = 30 * S;
        if (unsigned t = image("cursor")) { use(t, 0); quad(mx, my, q * 1.4f, q * 1.4f, 0, 0, 1, 1, 0xFFFFFFFF, 0xFFFFFFFF, 0); }
        else for (int k = 0; k < 2; k++) { float g = k ? 2 * S + 1 : 3.4f * S + 2; uint32_t c = k ? 0xFF30FF60 : 0xC0000000; rect(mx - q / 2, my - g / 2, q, g, c); rect(mx - g / 2, my - q / 2, g, q, c); }
    }
    flush();
    glDisable(GL_BLEND);
}
void Ui::loading(float part, const std::string &line, int w, int h) {
    W = w; H = h; S = H / 1200.0f;
    begin();
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (unsigned t = image("new-cover")) {                  // the map's own loading picture, filling the screen
        auto d = dim[t];
        float k = std::max((float)W / d.first, (float)H / d.second), a = d.first * k, b = d.second * k;
        use(t, 0);
        quad((W - a) / 2, (H - b) / 2, a, b, 0, 0, 1, 1, 0xFFFFFFFF, 0xFFFFFFFF, 0);
    }
    float bw = W * .6f, x = (W - bw) / 2, y = H * .93f;
    rect(x - 2, y - 2, bw + 4, 12 * S + 4, 0xC0000000);
    rect(x, y, bw * std::min(1.f, std::max(0.f, part)), 12 * S, 0xFF2FA8FF);
    static Style st;
    st.h = 'c';
    text(line, st, 0, x, y - 40 * S, bw, 30 * S, 1, 26 * S);
    if (padHelp) keysTable();
    flush();
    glDisable(GL_BLEND);
}
float Ui::keysTable() {
    static const char *rows[][2] = {
        {"A / 轻触", "点选、确认"}, {"X", "购买 / 上场"}, {"Y", "暂存"}, {"ZL", "出售"}, {"ZR", "升级卡牌"}, {"R", "刷新酒馆"}, {"L", "升级酒馆"}, {"－", "锁定酒馆"}, {"＋", "准备就绪"}, {"B", "取消 / 关闭"},
        {"左摇杆", "移动光标"}, {"十字键", "跳到下一个目标"}, {"右摇杆 / 拖动", "移动镜头"}, {"按下右摇杆 / 双指", "缩放"}, {"长按", "查看说明"}, {"按下左摇杆", "本页"}, {"＋ 和 － 一起按住", "退出游戏"}};
    int n = sizeof rows / sizeof *rows, half = (n + 1) / 2;
    float lh = 56 * S, w = 1500 * S, h = lh * half + 50 * S, x = (W - w) / 2, y = (H - h) / 2 - 40 * S;
    rect(x, y, w, h, 0xD0081420);
    static Style a, b;
    a.h = 'r'; b.h = 'l';
    for (int i = 0; i < n; i++) {
        float cx = x + (i / half) * w / 2, cy = y + 25 * S + (i % half) * lh;
        text(rows[i][0], a, 0xFF62C8FF, cx, cy, 340 * S, lh, 1, 32 * S);
        text(rows[i][1], b, 0xFFFFFFFF, cx + 365 * S, cy, 370 * S, lh, 1, 32 * S);
    }
    return y + h;
}
void Ui::choice(const char *name, int code, float x, float y, float w, float h, float mx, float my, bool pointer) {
    bool over = pointer && mx >= x && mx < x + w && my >= y && my < y + h;
    static Style st;
    st.h = st.v = 'c';
    if (unsigned t = image(over ? "standardgluebuttonhover" : "standardgluebuttonnormal")) frame(t, x, y, w, h, 0xFFFFFFFF, 0, .5f); else rect(x, y, w, h, 0xE0103050);
    text(name, st, 0xFFFFFFFF, x + 8 * S, y, w - 16 * S, h, 1, 36 * S);
    boxes.push_back({code, x, y, w, h, true, false, 3});
}
// How the match went for everybody, and what next.
void Ui::finish(const Scene &s, float mx, float my, bool pointer) {
    std::vector<int> who;
    for (int p = 1; p < 9; p++) if (s.place[p] > 0 || s.life[p] > 0) who.push_back(p);
    std::sort(who.begin(), who.end(), [&](int a, int b) {                                  // those still in by their life, then in the order they went out
        bool la = s.life[a] > 0, lb = s.life[b] > 0;
        return la != lb ? la : la && s.life[a] != s.life[b] ? s.life[a] > s.life[b] : s.place[a] != s.place[b] ? s.place[a] < s.place[b] : a < b;
    });
    int mine = 0;
    for (size_t i = 0; i < who.size(); i++) if (who[i] == s.human) mine = (int)i + 1;
    if (s.place[s.human] > 0) mine = s.place[s.human];
    static Style head, left, right;
    head.h = head.v = left.v = right.v = 'c'; left.h = 'l'; right.h = 'r';
    boxes.clear();
    rect(0, 0, (float)W, (float)H, 0xA0000000);
    const float w = 1180 * S, row = 68 * S, h = 300 * S + row * std::max<size_t>(1, who.size()), x = (W - w) / 2, y = (H - h) / 2;
    rect(x - 3 * S, y - 3 * S, w + 6 * S, h + 6 * S, 0xFF2A78C0);
    rect(x, y, w, h, 0xF4081420);
    text(s.ended == 1 || mine == 1 ? "胜利！" : mine ? "第 " + std::to_string(mine) + " 名" : "本局结束", head, s.ended == 1 || mine == 1 ? 0xFFFFD850 : 0xFFFFFFFF, x, y + 20 * S, w, 100 * S, 1, 76 * S);
    for (size_t i = 0; i < who.size(); i++) {
        const int p = who[i], life = std::max(0, s.life[p]);
        const float ry = y + 130 * S + row * i, full = 480 * S, bx = x + 500 * S;
        if (p == s.human) rect(x + 14 * S, ry, w - 28 * S, row - 4 * S, 0x6030A0FF);
        text(std::to_string(i + 1), right, 0xFFA0C8E8, x + 20 * S, ry, 70 * S, row - 4 * S, 1, 42 * S);
        text(p == s.human ? "玩家" : "电脑 " + std::to_string(p), left, p == s.human ? 0xFFFFFFFF : 0xFFD0D8E0, x + 130 * S, ry, 330 * S, row - 4 * S, 1, 42 * S);
        if (!life) { text("出局", left, 0xFF8090A0, bx, ry, 300 * S, row - 4 * S, 1, 36 * S); continue; }
        rect(bx, ry + 20 * S, full, row - 44 * S, 0xFF203040);
        rect(bx, ry + 20 * S, full * std::min(1.f, life / 100.f), row - 44 * S, life > 66 ? 0xFF28C838 : life > 33 ? 0xFFE8C820 : 0xFFE03828);
        text(std::to_string(life), right, 0xFFFFFFFF, bx + full, ry, 110 * S, row - 4 * S, 1, 42 * S);
    }
    const float bw = (w - 100 * S) / 3, by = y + h - 140 * S;
    choice("再来一局", AGAIN, x + 30 * S, by, bw, 110 * S, mx, my, pointer);
    choice("继续观看", WATCH, x + 50 * S + bw, by, bw, 110 * S, mx, my, pointer);
    choice("退出游戏", LEAVE, x + 70 * S + 2 * bw, by, bw, 110 * S, mx, my, pointer);
}
// The port's own page: what the keys do, and the pages of the map that its players open with F4 to F8.
void Ui::page(float mx, float my, bool pointer) {
    static const struct { const char *name; int key; } go[] = {{"更新说明", 91}, {"酒馆百科", 94}, {"个人数据和设置", 93}, {"社区", 92}, {"赞助鸣谢", 90}, {"返回", 0}};
    rect(0, 0, (float)W, (float)H, 0xA0000000);
    boxes.clear();
    float y = keysTable() + 16 * S, w = 1500 * S / 6, x = (W - 1500 * S) / 2, h = 90 * S;
    static Style st;
    st.h = st.v = 'c';
    for (int i = 0; i < 6; i++, x += w) {
        bool over = pointer && mx >= x && mx < x + w && my >= y && my < y + h;
        if (unsigned t = image(over ? "standardgluebuttonhover" : "standardgluebuttonnormal")) frame(t, x + 3 * S, y, w - 6 * S, h, 0xFFFFFFFF, 0, .5f); else rect(x + 3 * S, y, w - 6 * S, h, 0xE0103050);
        text(go[i].name, st, 0xFFFFFFFF, x + 8 * S, y, w - 16 * S, h, 1, 30 * S);
        boxes.push_back({PAGE + go[i].key, x, y, w, h, true, false, 3});
    }
    x = (W - 1500 * S) / 2; y += h + 14 * S;
    choice(sure == AGAIN ? "再按一次，重新开始" : "重新开始一局", AGAIN, x + 3 * S, y, 494 * S, 100 * S, mx, my, pointer);
    choice(strong ? "电脑水平：高手" : "电脑水平：普通", LEVEL, x + 503 * S, y, 494 * S, 100 * S, mx, my, pointer);
    choice(sure == LEAVE ? "再按一次，退出游戏" : "退出游戏", LEAVE, x + 1003 * S, y, 494 * S, 100 * S, mx, my, pointer);
}
void Ui::help(int w, int h) { W = w; H = h; S = H / 1200.0f; begin(); keysTable(); flush(); glDisable(GL_BLEND); }
void Ui::label(const std::string &t, float x, float y, float size, uint32_t c, int w, int h) {
    W = w; H = h; S = H / 1200.0f;
    begin();
    static Style st;
    text(t, st, c, x, y, 0, 0, 1, size);
    flush();
    glDisable(GL_BLEND);
}
