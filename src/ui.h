// Draws the interface the map has built: images, marked-up text in the original fonts, tooltips, unit bars, messages.
#pragma once
#include "render.h"

class Ui {
public:
    bool init(Pak &pak, Render &r, std::string &err);
    void draw(const Scene &s, float mx, float my, bool pointer, int W, int H, double ms, bool drawCursor);
    int hit(float x, float y, float reach = 0) const;                        // the button under a pixel, 0 if none; below 0: that entry of the open list
    int typeOf(int control) const { for (auto &b : boxes) if (b.control == control) return b.type; return 0; }
    int over() const { return hoverId; }                    // what the pointer stands on
    bool quits() const { return quit; }                     // a button that the key Q presses is shown (放弃, 关闭)
    bool watches() const { return watch; }                  // the keys A and D change whom one watches
    int closer() const { return cross; }                    // the topmost button with a cross, 0 if none
    int open = 0;                                           // the list whose entries are shown
    bool menu = false, marks = false;                       // the port's own page: keys, and the map's pages that a keyboard would open with F4 to F8; marks: pad names on buttons
    bool ending = false;                                    // the match is over: how it went, and what next
    int level = 3, picture = 1, effects = 1;                // the computer players' level, picture quality and effects, as Game has them
    int sure = 0;                                           // the choice that is asked a second time
    enum { PAGE = 1 << 20, AGAIN = PAGE + 200, WATCH, LEAVE, LEVEL, PICTURE, EFFECTS };                                // its buttons: this + the key
    bool tipAt(float x, float y) const;                     // is there something to explain here
    void loading(float part, const std::string &line, int W, int H);
    void help(int W, int H);                                    // what the pad and touch do
    bool padHelp = false;                                       // also on the loading screen
    bool phone = false;                                         // a small screen, however many dots it has, and usually no pad
    bool small() const { return H < 900 || phone; }
    template <class F> void each(F f) const { for (auto &b : boxes) if (b.button && b.w > 2 && (!open || b.control < 0) && ((!menu && !ending) || b.control >= PAGE)) f(b.x, b.y, b.w, b.h); }
    void label(const std::string &t, float x, float y, float size, uint32_t argb, int W, int H);    // own small notes
    std::set<std::string> missing;                          // images the map asked for that the pack does not have
    int pressed = 0;                                        // the button being held

private:
    struct Style { std::string font = "ugcsg00m.ttf"; int px = 20; char h = 'l', v = 't'; uint32_t top = 0xFFFFFFFF, bot = 0xFFFFFFFF, glow = 0; int flags = 0, shadow = 0, outline = 0; };
    struct Glyph { float u0, v0, u1, v1; int w, h, l, t; float adv; bool ok; };
    struct Face { void *ft = nullptr; std::vector<uint8_t> d; };
    struct Item { float x; uint32_t cp; int font; int px; uint32_t top, bot; float w; unsigned img; float iw, ih; };
    struct Line { std::vector<Item> it; float w = 0, h = 0; };
    struct Layout { std::vector<Line> l; float w = 0, h = 0; };
    struct V { float x, y, u, v; uint32_t c; float m; };
    struct Box { int control; float x, y, w, h; bool button, tip; int type; };
    Pak *pak = nullptr;
    Render *r = nullptr;
    void *lib = nullptr;
    std::vector<Face> faces;
    std::unordered_map<std::string, int> faceId;
    std::unordered_map<std::string, Style> styles;
    std::unordered_map<uint64_t, Glyph> glyphs;
    std::unordered_map<std::string, Layout> layouts;
    std::unordered_map<std::string, unsigned> img;
    std::unordered_map<unsigned, std::pair<int, int>> dim;
    std::vector<V> batch;
    std::vector<Box> boxes;
    std::unordered_map<std::string, float> grown;           // by dialog and style: how much larger its letters may be on a small screen
    uint64_t sized = 0;
    unsigned prog = 0, vao = 0, vb = 0, atlas = 0, cur = 0;
    int curBlend = 0, ax = 1, ay = 1, ah = 0, W = 1, H = 1, hoverId = 0, cross = 0;
    bool quit = false, watch = false;
    float watchX = 0, watchY = 0;                           // the middle of the line that names whom one watches
    double hoverAt = 0;
    float S = 1;

    unsigned image(const std::string &n);
    int face(const std::string &n);
    const Glyph &glyph(int f, int px, bool bold, uint32_t cp);
    const Style &style(const std::string &n);
    Layout &layout(const std::string &t, const Style &st, uint32_t color, float px, float width);
    void text(const std::string &t, const Style &st, uint32_t color, float x, float y, float w, float h, float alpha, float px);
    void begin();
    float keysTable();                                      // returns where it ends
    void page(float mx, float my, bool pointer);
    struct Run { unsigned tex; int blend, first, count; };                 // one after the other, all out of one upload
    std::vector<Run> runs;
    void flush(), send();
    void use(unsigned t, int blend);
    void quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, uint32_t top, uint32_t bot, float mode, float rot = 0);
    void rect(float x, float y, float w, float h, uint32_t argb) { use(0, 0); quad(x, y, w, h, 0, 0, 1, 1, argb, argb, 2); }
    void frame(unsigned t, float x, float y, float w, float h, uint32_t argb, float v0 = 0, float v1 = 1);
    void nine(unsigned t, float x, float y, float w, float h, float corner, uint32_t argb, float v0 = 0, float v1 = 1);
    void cap(unsigned t, float x, float y, float w, float h, uint32_t argb, float v0, float v1, float grey = 0, int blend = 0);
    void bars(const Scene &s);
    void finish(const Scene &s, float mx, float my, bool pointer);
    void choice(const char *name, int code, float x, float y, float w, float h, float mx, float my, bool pointer);
    void messages(const Scene &s);
    void list(const SUi &u, float mx, float my, bool pointer);
    void grow(const Scene &s);
    const Style &styleOf(const SUi &u);
    std::string marked(const std::string &t) const;
};
