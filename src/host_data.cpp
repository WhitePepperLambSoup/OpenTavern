// Loading: XML, game data tables, text tables, map objects.
#include "host.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

FILE *(*openData)(const char *) = [](const char *path) { return fopen(path, "rb"); };
static bool slurp(const std::string &path, std::string &out) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return false;
    std::stringstream s;
    s << f.rdbuf();
    out = s.str();
    return true;
}

// ---------------------------------------------------------------- XML
static std::string unescape(const std::string &s) {
    if (s.find('&') == std::string::npos) return s;
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '&') { o += s[i]; continue; }
        size_t e = s.find(';', i);
        if (e == std::string::npos) { o += s[i]; continue; }
        std::string n = s.substr(i + 1, e - i - 1);
        if (n == "lt") o += '<'; else if (n == "gt") o += '>'; else if (n == "amp") o += '&';
        else if (n == "quot") o += '"'; else if (n == "apos") o += '\'';
        else { o += s[i]; continue; }
        i = e;
    }
    return o;
}

bool xmlParse(const std::string &s, Xml &root) {
    std::vector<Xml *> st{&root};
    size_t i = 0, n = s.size();
    while ((i = s.find('<', i)) != std::string::npos) {
        if (!s.compare(i, 4, "<!--")) { i = s.find("-->", i); if (i == std::string::npos) break; i += 3; continue; }
        if (s[i + 1] == '?' || s[i + 1] == '!') { i = s.find('>', i); if (i == std::string::npos) break; continue; }
        if (s[i + 1] == '/') { if (st.size() > 1) st.pop_back(); i = s.find('>', i); if (i == std::string::npos) break; continue; }
        size_t p = ++i;
        while (p < n && !isspace((uint8_t)s[p]) && s[p] != '>' && s[p] != '/') p++;
        st.back()->kids.emplace_back();
        Xml *x = &st.back()->kids.back();
        x->name = s.substr(i, p - i);
        bool closed = false;
        while (p < n && s[p] != '>') {
            if (s[p] == '/') { closed = true; p++; continue; }
            if (isspace((uint8_t)s[p])) { p++; continue; }
            size_t q = p;
            while (q < n && s[q] != '=' && s[q] != '>' && !isspace((uint8_t)s[q])) q++;
            std::string k = s.substr(p, q - p);
            while (q < n && isspace((uint8_t)s[q])) q++;
            if (q < n && s[q] == '=') {
                q++;
                while (q < n && isspace((uint8_t)s[q])) q++;
                char c = s[q];
                size_t e = s.find(c, q + 1);
                if (e == std::string::npos) return false;
                x->attr.push_back({k, unescape(s.substr(q + 1, e - q - 1))});
                q = e + 1;
            }
            p = q == p ? p + 1 : q;
        }
        i = p;
        if (!closed) st.push_back(x);
    }
    return !root.kids.empty();
}

// ---------------------------------------------------------------- data tables
// Classes are named C<kind><variant>; the file name gives the kind ("UnitData.xml" holds CUnit).
static std::string kindOfFile(const std::string &p) {
    std::string s = fs::u8path(p).stem().string();
    if (s.size() > 4 && (s.substr(s.size() - 4) == "Data" || s.substr(s.size() - 4) == "data")) s.resize(s.size() - 4);
    for (auto &c : s) c = (char)tolower((uint8_t)c);
    return s;
}
static std::string low(std::string s) { for (auto &c : s) c = (char)tolower((uint8_t)c); return s; }

void Catalog::load(const std::string &dir) {
    bases.clear(); lists.clear();
    std::error_code ec;
    for (auto &de : fs::directory_iterator(fs::u8path(dir), ec)) {
        std::string path = de.path().u8string(), src;
        if (low(de.path().extension().string()) != ".xml" || !slurp(path, src)) continue;
        Xml root;
        if (!xmlParse(src, root)) continue;
        std::string kind = kindOfFile(path);
        for (auto &cat : root.kids) for (auto &e : cat.kids) {
            const std::string *id = e.get("id"), *par = e.get("parent"), *def = e.get("default");
            if (!id) {
                if (def && *def == "1") { auto &d = defaults[e.name]; d.cls = e.name; for (auto &k : e.kids) d.f.push_back(std::move(k)); }
                continue;
            }
            auto &m = data[kind];
            auto it = m.find(*id);
            if (it == m.end()) { it = m.emplace(*id, Entry{}).first; it->second.cls = e.name; it->second.id = *id; order[kind].push_back(*id); }
            if (par) it->second.parent = *par;
            for (auto &a : e.attr)                          // short form: fields written as attributes
                if (a.first != "id" && a.first != "parent" && a.first != "default") { Xml x; x.name = a.first; x.attr.push_back({"value", a.second}); it->second.f.push_back(x); }
            for (auto &k : e.kids) it->second.f.push_back(std::move(k));
        }
    }
}
// ---------------------------------------------------------------- the same tables as one file
class Out { public: std::vector<uint8_t> b; void n(uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> i * 8)); } void s(const std::string &t) { n((uint32_t)t.size()); b.insert(b.end(), t.begin(), t.end()); } };
class In { public: const uint8_t *p, *e; bool bad = false; uint32_t n() { if (e - p < 4) { bad = true; return 0; } uint32_t v; memcpy(&v, p, 4); p += 4; return v; }
           std::string s() { uint32_t k = n(); if (k > (size_t)(e - p)) { bad = true; return ""; } std::string t((const char *)p, k); p += k; return t; } };
static void put(Out &o, const std::vector<Xml> &l) { o.n((uint32_t)l.size()); for (auto &x : l) { o.s(x.name); o.n((uint32_t)x.attr.size()); for (auto &a : x.attr) { o.s(a.first); o.s(a.second); } put(o, x.kids); } }
static void take(In &i, std::vector<Xml> &l) { uint32_t n = i.n(); if (i.bad || n > 1000000) { i.bad = true; return; } l.resize(n); for (auto &x : l) { x.name = i.s(); x.attr.resize(std::min(i.n(), 1000u)); for (auto &a : x.attr) { a.first = i.s(); a.second = i.s(); } take(i, x.kids); if (i.bad) return; } }
void Catalog::save(Out &o, const std::set<std::string> &kinds) const {
    auto entry = [&](const Entry &e) { o.s(e.cls); o.s(e.id); o.s(e.parent); put(o, e.f); };
    uint32_t n = 0;
    for (auto &d : data) n += kinds.count(d.first) != 0;
    o.n(n);
    for (auto &d : data) if (kinds.count(d.first)) { o.s(d.first); o.n((uint32_t)d.second.size()); for (auto &id : ids(d.first)) entry(d.second.at(id)); }
    o.n((uint32_t)defaults.size());
    for (auto &d : defaults) { o.s(d.first); entry(d.second); }
}
void Catalog::open(In &i) {
    auto entry = [&](Entry &e) { e.cls = i.s(); e.id = i.s(); e.parent = i.s(); take(i, e.f); };
    for (uint32_t k = i.n(); k-- && !i.bad; ) {
        std::string kind = i.s();
        uint32_t n = i.n();
        auto &m = data[kind];
        auto &l = order[kind];
        m.reserve(n);
        while (n-- && !i.bad) { Entry e; entry(e); l.push_back(e.id); m.emplace(e.id, std::move(e)); }
    }
    for (uint32_t k = i.n(); k-- && !i.bad; ) { std::string c = i.s(); entry(defaults[c]); }
}
const Catalog::Entry *Catalog::find(const std::string &kind, const std::string &id) const {
#ifdef TAVERN_ASKED
    asked.insert(kind);
#endif
    auto d = data.find(kind);
    if (d == data.end()) return nullptr;
    auto i = d->second.find(id);
    return i == d->second.end() ? nullptr : &i->second;
}
const std::vector<std::string> &Catalog::ids(const std::string &kind) const {
    static const std::vector<std::string> none;
    auto i = order.find(kind);
    return i == order.end() ? none : i->second;
}
size_t Catalog::size() const { size_t n = 0; for (auto &d : data) n += d.second.size(); return n; }

const Xml *Catalog::lookup(const Entry *e, const std::string &name, const std::string &index, int depth) const {
    if (!e || depth > 12) return nullptr;
    int pos = 0;
    bool num = index.empty() || isdigit((uint8_t)index[0]);
    int want = num ? atoi(index.c_str()) : -1;
    const Xml *hit = nullptr;
    for (auto &k : e->f) {
        if (k.name != name) continue;
        const std::string *ix = k.get("index");
        if (ix ? (*ix == index || (index.empty() && *ix == "0")) : num && (index.empty() || pos == want)) hit = &k;
        if (!ix) pos++;
    }
    if (hit) return hit;
    if (!e->parent.empty()) {
        for (auto &d : data) if (d.second.count(e->id) && &d.second.at(e->id) == e) {
            auto p = d.second.find(e->parent);
            if (p != d.second.end() && &p->second != e) if (auto r = lookup(&p->second, name, index, depth + 1)) return r;
            break;
        }
    }
    if (e->id.empty()) return nullptr;                      // a class's defaults, then those of the classes it is derived from
    for (const Entry *d : basesOf(e->cls)) if (auto r = lookup(d, name, index, 12)) return r;
    return nullptr;
}
const std::vector<const Catalog::Entry *> &Catalog::basesOf(const std::string &cls) const {
    auto i = bases.find(cls);
    if (i != bases.end()) return i->second;
    std::vector<const Entry *> o;
    for (std::string c = cls; c.size() > 2; c.pop_back()) { auto d = defaults.find(c); if (d != defaults.end() && (c.size() == cls.size() || isupper((uint8_t)cls[c.size()]))) o.push_back(&d->second); }
    return bases[cls] = o;
}

// All places that define a field, the one that counts first; a structure takes each of its parts from the first place that has it.
bool Catalog::every(const Entry *e, const std::string &name, const std::string &index, std::vector<const Xml *> &o, int depth) const {
    if (!e || depth > 12) return false;
    bool num = index.empty() || isdigit((uint8_t)index[0]);
    int pos = 0, want = num ? atoi(index.c_str()) : -1;
    size_t from = o.size();
    for (auto &k : e->f) {
        if (k.name != name) continue;
        const std::string *ix = k.get("index");
        if (ix ? (*ix == index || (index.empty() && *ix == "0")) : num && (index.empty() || pos == want)) o.push_back(&k);
        if (!ix) pos++;
    }
    std::reverse(o.begin() + from, o.end());
    for (size_t i = from; i < o.size(); i++) if (auto r = o[i]->get("removed")) if (*r == "1") { o.resize(i); return true; }
    if (!e->parent.empty()) for (auto &d : data) {
        auto me = d.second.find(e->id);
        if (me == d.second.end() || &me->second != e) continue;
        auto p = d.second.find(e->parent);
        if (p != d.second.end() && &p->second != e) return every(&p->second, name, index, o, depth + 1);      // it goes on to the defaults by itself
        break;
    }
    if (!e->id.empty()) for (const Entry *d : basesOf(e->cls)) if (every(d, name, index, o, 12)) return true;
    return false;
}
static bool dig(const std::vector<const Xml *> &c, const std::vector<std::pair<std::string, std::string>> &path, size_t k, std::string &out) {
    for (const Xml *x : c) {
        if (k == path.size()) {
            if (auto v = x->get("value")) { out = *v; return true; }
            if (auto v = x->get("Link")) { out = *v; return true; }
            continue;
        }
        const std::string &name = path[k].first, &ix = path[k].second;
        std::vector<const Xml *> sub;
        int pos = 0;
        for (auto &q : x->kids) if (q.name == name) {
            const std::string *j = q.get("index");
            if (j ? (*j == ix || (ix.empty() && *j == "0")) : ix.empty() || (isdigit((uint8_t)ix[0]) && pos == atoi(ix.c_str()))) sub.insert(sub.begin(), &q);
            pos++;
        }
        if (!sub.empty() && dig(sub, path, k + 1, out)) return true;
        if (k + 1 == path.size() && ix.empty()) if (auto a = x->get(name.c_str())) { out = *a; return true; }      // written as an attribute of the parent element
    }
    return false;
}
std::string Catalog::field(const std::string &kind, const std::string &id, const std::string &path) const {
    std::vector<std::pair<std::string, std::string>> parts;
    for (size_t i = 0; i < path.size(); ) {
        size_t d = path.find('.', i), b = path.find('[', i);
        if (d == std::string::npos) d = path.size();
        std::string ix;
        if (b < d) { size_t c = path.find(']', b); ix = path.substr(b + 1, c - b - 1); }
        parts.push_back({path.substr(i, std::min(b, d) - i), ix});
        i = d + 1;
    }
    std::vector<const Xml *> c;
    std::string out;
    if (parts.empty()) return out;
    every(find(kind, id), parts[0].first, parts[0].second, c, 0);
    dig(c, parts, 1, out);
    return out;
}
// Array fields: a child adds to its parent's entries; an index changes or removes one of them.
static void blend(Xml &to, const Xml &from) {                       // a later layer names only what it changes
    for (auto &a : from.attr) {
        if (a.first == "index") continue;
        bool had = false;
        for (auto &b : to.attr) if (b.first == a.first) { b.second = a.second; had = true; }
        if (!had) to.attr.push_back(a);
    }
    for (auto &k : from.kids) {
        auto ix = k.get("index");
        bool many = k.name == "Unit" || (k.name.size() > 5 && !k.name.compare(k.name.size() - 5, 5, "Array"));
        int at = -1, n = 0, want = ix && isdigit((uint8_t)(*ix)[0]) ? atoi(ix->c_str()) : -1;
        for (size_t i = 0; i < to.kids.size() && at < 0; i++) {
            if (to.kids[i].name != k.name) continue;
            auto jx = to.kids[i].get("index");
            if (ix ? (jx ? *jx == *ix : n == want) : !jx && !many) at = (int)i;
            n++;
        }
        auto rm = k.get("removed");
        if (rm && *rm == "1") { if (at >= 0) to.kids.erase(to.kids.begin() + at); }
        else if (at >= 0) blend(to.kids[at], k);
        else to.kids.push_back(k);
    }
}
std::vector<const Xml *> Catalog::list(const std::string &kind, const std::string &id, const std::string &name) const {
    static std::mutex busy;
    std::lock_guard<std::mutex> one(busy);
    auto &known = lists[kind + "|" + id + "|" + name];
    if (!known.first) { known.second = gather(kind, id, name); known.first = true; }
    return known.second;
}
std::vector<const Xml *> Catalog::gather(const std::string &kind, const std::string &id, const std::string &name) const {
    std::vector<const Entry *> chain;
    for (const Entry *e = find(kind, id); e && chain.size() < 12; ) {
        chain.push_back(e);
        const Entry *p = e->parent.empty() ? nullptr : find(kind, e->parent);
        e = p == e ? nullptr : p;
    }
    if (chain.empty()) return {};
    for (const Entry *d : basesOf(chain[0]->cls)) chain.push_back(d);
    std::vector<const Xml *> o;
    for (size_t i = chain.size(); i-- > 0; ) for (auto &k : chain[i]->f) {
        if (k.name != name) continue;
        auto ix = k.get("index");
        auto rm = k.get("removed");
        if (!ix || !isdigit((uint8_t)(*ix)[0])) { o.push_back(&k); continue; }
        size_t n = (size_t)atoi(ix->c_str());
        if (n > 500) continue;
        if (n >= o.size()) { if (!rm) { o.resize(n + 1, nullptr); o[n] = &k; } }
        else if (rm && *rm == "1") o[n] = nullptr;
        else if (!o[n]) o[n] = &k;
        else { blended.push_back(*o[n]); blend(blended.back(), k); o[n] = &blended.back(); }
    }
    o.erase(std::remove(o.begin(), o.end(), nullptr), o.end());
    return o;
}

int Catalog::count(const std::string &kind, const std::string &id, const std::string &path) const {
    const Entry *e = find(kind, id);
    int n = 0, top = -1;
    for (int d = 0; e && d < 12; d++) {
        for (auto &k : e->f) if (k.name == path) { auto ix = k.get("index"); if (ix && isdigit((uint8_t)(*ix)[0])) top = std::max(top, atoi(ix->c_str())); else n++; }
        if (n || e->parent.empty()) break;
        const Entry *p = find(kind, e->parent);
        if (p == e) break;
        e = p;
    }
    return std::max(n, top + 1);
}

// ---------------------------------------------------------------- text and objects
void Host::loadText(const std::string &dir) {
    std::error_code ec;
    for (const char *f : {"gamestrings.txt", "objectstrings.txt", "triggerstrings.txt", "gamehotkeys.txt"}) {
        for (auto &de : fs::directory_iterator(fs::u8path(dir), ec)) {
            if (low(de.path().filename().u8string()) != f) continue;
            std::string s;
            slurp(de.path().u8string(), s);
            size_t i = 0;
            while (i < s.size() && i < 4 && (s[i] & 0x80)) i++;              // the mark at the start of the file, damaged on purpose in some versions
            while (i < s.size()) {
                size_t e = s.find('\n', i);
                if (e == std::string::npos) e = s.size();
                size_t q = s.find('=', i), z = e;
                if (z > i && s[z - 1] == '\r') z--;
                if (q < z) {
                    std::string k = s.substr(i, q - i);
                    size_t sl = k.find("///");
                    if (sl != std::string::npos) k.resize(sl);
                    std::string &v = strings[k] = s.substr(q + 1, z - q - 1);
                    if ((sl = v.find("///")) != std::string::npos) { while (sl && v[sl - 1] == ' ') sl--; v.resize(sl); }      // what follows is a note for translators
                }
                i = e + 1;
            }
        }
    }
}

static std::vector<double> nums(const std::string *s) {
    std::vector<double> v;
    if (s) for (const char *p = s->c_str(); *p; ) { char *e; v.push_back(strtod(p, &e)); if (e == p) break; p = *e == ',' ? e + 1 : e; }
    return v;
}

void Host::loadObjects() {
    const std::string &s = mapFile["MapInfo"], &sr = mapFile["Regions"], &so = mapFile["Objects"];
    if (s.size() > 24 && !s.compare(0, 4, "IpaM")) {
        int32_t v[6];
        memcpy(v, s.data(), 24);
        int at = v[1] >= 0x18 ? 4 : 2;
        if (v[at] > 0 && v[at] <= 256 && v[at + 1] > 0 && v[at + 1] <= 256) { mapW = v[at]; mapH = v[at + 1]; }
    }
    Xml r;
    if (!sr.empty() && xmlParse(sr, r))
        for (auto &top : r.kids) for (auto &g : top.kids) {
            auto id = g.get("id");
            if (g.name != "region" || !id) continue;
            Rgn o;
            for (auto &k : g.kids) {
                if (k.name != "shape") continue;
                auto ty = k.get("type"), neg = k.get("negative");
                Rgn::S sh{!neg || *neg != "1", ty && *ty == "circle", 0, 0, 0, 0};
                for (auto &q : k.kids) {
                    auto v = nums(q.get("value"));
                    if (q.name == "quad" && v.size() == 4) { sh.a = gx::fx(v[0]); sh.b = gx::fx(v[1]); sh.c = gx::fx(v[2]); sh.d = gx::fx(v[3]); }
                    if (q.name == "center" && v.size() >= 2) { sh.a = gx::fx(v[0]); sh.b = gx::fx(v[1]); }
                    if (q.name == "radius" && !v.empty()) sh.c = gx::fx(v[0]);
                }
                o.s.push_back(sh);
            }
            regions.push_back(o);
            regionIds[atoi(id->c_str())] = (int)regions.size() - 1;
        }
    Xml q;
    if (!so.empty() && xmlParse(so, q))
        for (auto &top : q.kids) for (auto &g : top.kids) {
            auto id = g.get("Id");
            if (!id) continue;
            int key = (int)strtoul(id->c_str(), nullptr, 10);
            auto p = nums(g.get("Position"));
            if (p.size() < 2) continue;
            if (g.name == "ObjectPoint") pointIds[key] = point(gx::fx(p[0]), gx::fx(p[1]));
            if (g.name == "ObjectUnit") {
                auto ty = g.get("UnitType"), ow = g.get("Player"), ro = g.get("Rotation");
                if (ty) unitIds[key] = makeUnit(*ty, ow ? atoi(ow->c_str()) : 0, gx::fx(p[0]), gx::fx(p[1]), ro ? gx::fx(atof(ro->c_str()) * 57.29578) : 0);
            }
        }
}

bool Host::loadWeights(const std::string &file, const std::string &before) {
    std::string s;
    if (!slurp(file, s)) return false;
    for (size_t i = 0, e; i < s.size(); i = e + 1) {
        e = std::min(s.find('\n', i), s.size());
        size_t t = s.find('\t', i);
        if (t < e) weights[before + s.substr(i, t - i)] = atoi(s.c_str() + t + 1);
    }
    return true;
}
bool Host::load(const std::vector<std::string> &roots, const std::vector<std::string> &data, const std::string &mapDir) {
    std::map<std::string, std::string> index;               // lower-case relative path -> real path, first root wins
    for (auto &r : roots) {
        std::error_code ec;
        for (auto &de : fs::recursive_directory_iterator(fs::u8path(r), ec)) {
            if (!de.is_regular_file(ec) || low(de.path().extension().string()) != ".galaxy") continue;
            std::string rel = low(de.path().u8string().substr(r.size() + 1));
            std::replace(rel.begin(), rel.end(), '\\', '/');
            index.emplace(rel, de.path().u8string());
        }
    }
    vm.loader = [index](const std::string &name, std::string &out) {
        std::string n = low(name);
        std::replace(n.begin(), n.end(), '\\', '/');
        if (n.size() < 7 || n.substr(n.size() - 7) != ".galaxy") n += ".galaxy";
        auto i = index.find(n);
        return i != index.end() && slurp(i->second, out);
    };
    for (auto &d : data) {
        std::error_code ec;
        for (auto &de : fs::directory_iterator(fs::u8path(d), ec)) {
            std::string n = low(de.path().filename().u8string());
            if (n == "base.sc2data") for (auto &x : fs::directory_iterator(de.path(), ec))
                if (low(x.path().filename().u8string()) == "gamedata" && x.is_directory()) cat.load(x.path().u8string());
            if (n == "zhcn.sc2data") for (auto &x : fs::directory_iterator(de.path(), ec))
                if (low(x.path().filename().u8string()) == "localizeddata") loadText(x.path().u8string());
        }
        if (d != mapDir) for (auto i = strings.begin(); i != strings.end(); ) i = i->first.compare(0, 8, "DocInfo/") ? std::next(i) : strings.erase(i);       // title and author of a dependency are not the map's
    }
    for (int pass = 0; pass < 2; pass++) for (auto &f : index) {   // named constants used by the host itself: natives first, then every other library
        if (f.first.compare(0, 12, "triggerlibs/") || (f.first == "triggerlibs/natives.galaxy") != (pass == 0)) continue;
        std::string s;
        slurp(f.second, s);
        for (size_t i = 0; (i = s.find("const int c_", i)) != std::string::npos; ) {
            i += 10;
            size_t e = s.find_first_of(" =\t", i), q = s.find('=', i);
            if (q == std::string::npos) break;
            std::string name = s.substr(i, e - i), v = s.substr(q + 1, s.find(';', q) - q - 1);
            if (consts.count(name)) continue;
            size_t sh = v.find("<<");
            consts[name] = sh == std::string::npos ? (int)strtol(v.c_str(), nullptr, 0) : 1 << atoi(v.c_str() + sh + 2);
            if (!name.compare(0, 13, "c_gameCatalog")) catalogName[consts[name]] = low(name.substr(13));
            if (!name.compare(0, 15, "c_unitAttribute")) attrName[consts[name]] = name.substr(15);
        }
    }
    for (const char *f : {"MapInfo", "Regions", "Objects"}) slurp(mapDir + "/" + f, mapFile[f]);
    if (weights.empty() && !roots.empty()) loadWeights(roots[0] + "/weights.tsv");
    loadObjects();
    {
        auto plain = vm.loader;
        vm.loader = [this, plain](const std::string &n, std::string &out) { if (!plain(n, out)) return false; sources[low(n)] = out; return true; };
    }
    return finish();
}
bool Host::finish() {
    if (!vm.compile("MapScript")) return false;
    vm.loader = nullptr;
    vm.onError = [this](gx::Thread &, const std::string &m) { if (!errorCount[m]++) log.push_back("script error: " + m); };
    bindAll();
    twister();
    return true;
}
// The map checks saved data with a Mersenne twister written in script: hundreds of millions of steps while it starts. The same
// arithmetic built in, used only after it has given exactly the numbers of the script version.
void Host::twister() {
    auto mt = vm.globalAt.find("MT"), ix = vm.globalAt.find("index");
    auto a = vm.funcId.find("SetSeed"), b = vm.funcId.find("Generate");
    if (mt == vm.globalAt.end() || ix == vm.globalAt.end() || a == vm.funcId.end() || b == vm.funcId.end()) return;
    if (vm.funcs[a->second].params.size() != 1 || !vm.funcs[b->second].params.empty() || (size_t)mt->second + 624 > vm.mem.size()) return;
    const int m = mt->second, x = ix->second;
    auto seed = [m, x](gx::VM &v, gx::Thread &, const int32_t *p) -> int32_t {
        int32_t *q = &v.mem[m];
        v.mem[x] = 0; q[0] = p[0];
        for (int i = 1; i < 624; i++) q[i] = (int32_t)(1812433253u * (uint32_t)(q[i - 1] ^ (q[i - 1] >> 30)) + (uint32_t)i);
        return 0;
    };
    auto turn = [m](gx::VM &v, gx::Thread &, const int32_t *) -> int32_t {
        int32_t *q = &v.mem[m];
        for (int i = 0; i < 624; i++) {
            int32_t y = (int32_t)(((uint32_t)q[i] & 0x80000000u) + ((uint32_t)q[i == 623 ? 0 : i + 1] & 0x7FFFFFFFu));
            q[i] = q[i < 227 ? i + 397 : i - 227] ^ (y >> 1);
            if (y & 1) q[i] ^= (int32_t)0x9908B0DFu;
        }
        return 0;
    };
    const std::vector<int32_t> before = vm.mem;
    gx::Thread t;
    bool same = true;
    for (int32_t s : {1, 0x12345678, -77, 2147483647}) {
        std::vector<int32_t> script, built;
        for (int k = 0; k < 2; k++) {
            vm.mem = before;
            if (!k) { vm.call("SetSeed", {s}); vm.call("Generate"); vm.call("Generate"); }
            else { seed(vm, t, &s); turn(vm, t, &s); turn(vm, t, &s); }
            (k ? built : script) = vm.mem;
        }
        same = same && script == built;
    }
    vm.mem = before;
    if (!same) return;
    vm.bound[a->second] = seed; vm.bound[b->second] = turn;
    vm.rejoin();
}
bool Host::saveRules(const std::string &file, const std::set<std::string> &kinds) const {
    Out o;
    o.s("TVR1");
    for (auto *m : {&mapFile, &sources}) { o.n((uint32_t)m->size()); for (auto &f : *m) { o.s(f.first); o.s(f.second); } }
    o.n((uint32_t)consts.size()); for (auto &c : consts) { o.s(c.first); o.n((uint32_t)c.second); }
    for (auto *m : {&catalogName, &attrName}) { o.n((uint32_t)m->size()); for (auto &c : *m) { o.n((uint32_t)c.first); o.s(c.second); } }
    o.n((uint32_t)strings.size()); for (auto &c : strings) { o.s(c.first); o.s(c.second); }
    o.n((uint32_t)weights.size()); for (auto &c : weights) { o.s(c.first); o.n((uint32_t)c.second); }
    cat.save(o, kinds);
    o.s("END");
    std::ofstream f(fs::u8path(file), std::ios::binary);
    f.write((const char *)o.b.data(), (std::streamsize)o.b.size());
    return (bool)f;
}
bool Host::loadRules(const std::string &file) {
    std::vector<uint8_t> d;
    if (FILE *f = openData(file.c_str())) {
        fseek(f, 0, SEEK_END); d.resize((size_t)ftell(f)); fseek(f, 0, SEEK_SET);
        if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
        fclose(f);
    }
    In i{d.data(), d.data() + d.size()};
    if (d.empty() || i.s() != "TVR1") return false;
    for (auto *m : {&mapFile, &sources}) for (uint32_t n = i.n(); n-- && !i.bad; ) { std::string k = i.s(); (*m)[k] = i.s(); }
    for (uint32_t n = i.n(); n-- && !i.bad; ) { std::string k = i.s(); consts[k] = (int)i.n(); }
    for (auto *m : {&catalogName, &attrName}) for (uint32_t n = i.n(); n-- && !i.bad; ) { int k = (int)i.n(); (*m)[k] = i.s(); }
    uint32_t ns = i.n(); strings.reserve(ns); while (ns-- && !i.bad) { std::string k = i.s(); strings[k] = i.s(); }
    for (uint32_t n = i.n(); n-- && !i.bad; ) { std::string k = i.s(); weights[k] = (int)i.n(); }
    cat.open(i);
    if (i.bad || i.s() != "END") return false;
    d.clear(); d.shrink_to_fit();
    loadObjects();
    vm.loader = [this](const std::string &n, std::string &out) { auto s = sources.find(low(n)); if (s == sources.end()) return false; out = s->second; return true; };
    bool ok = finish();
    sources.clear(); mapFile.clear();
    return ok;
}
