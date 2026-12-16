// Coarser versions of the models for small sizes on the screen: the same corners, fewer triangles. Called by thin.py.
// usage: thin <in> <out> [threads]
// in:  count, then for each model: corners, indices, surfaces; the corners (36 bytes each, see pack.py); the indices (16 bit); first, count, bits of each surface
// out: for each model: levels, indices; new place of each corner; for each level its error and first + count of each surface; the indices (16 bit)
// A corner is taken away by moving it onto a neighbour. What that does to the surface is measured with the corners of the full model that went before:
// how far they lie from what is left, how far the picture slides there, how much the light turns and whether other bones pull. The error is a length in the units of the model.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <queue>
#include <thread>
#include <atomic>
#include <vector>

struct V3 { double x, y, z; };
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator*(V3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
static double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static double len(V3 a) { return sqrt(dot(a, a)); }
static V3 unit(V3 a) { double l = len(a); return l > 1e-30 ? a * (1 / l) : V3{0, 0, 0}; }

#pragma pack(push, 1)
struct Corner { float p[3]; int8_t n[4]; int16_t t[2]; uint8_t b[4], w[4]; int8_t g[4]; int16_t u[2]; };
#pragma pack(pop)
static_assert(sizeof(Corner) == 36, "corner");

struct Quad { double a[10] = {}, w = 0;       // squared distance to many planes
    void plane(V3 n, double d, double k) { double v[4] = {n.x, n.y, n.z, d}; int i = 0; for (int r = 0; r < 4; r++) for (int c = r; c < 4; c++) a[i++] += v[r] * v[c] * k; w += k; }
    void add(const Quad &o) { for (int i = 0; i < 10; i++) a[i] += o.a[i]; w += o.w; }
    double at(V3 p) const { return std::max(0., a[0] * p.x * p.x + 2 * a[1] * p.x * p.y + 2 * a[2] * p.x * p.z + 2 * a[3] * p.x + a[4] * p.y * p.y + 2 * a[5] * p.y * p.z + 2 * a[6] * p.y + a[7] * p.z * p.z + 2 * a[8] * p.z + a[9]); }
};
struct Tri { int v[3]; int part; bool gone; };
struct Surface { uint32_t first, count, bits; };
struct Level { float error; std::vector<uint32_t> at; };         // first, count of each surface
struct Model {
    std::vector<Corner> c; std::vector<uint16_t> ix; std::vector<Surface> part;
    std::vector<uint16_t> place, out; std::vector<Level> level;
    void thin();
};

static double closest(V3 p, V3 a, V3 b, V3 c, double &u, double &v) {       // distance to a triangle; u, v: share of b and c there
    V3 ab = b - a, ac = c - a, ap = p - a;
    double d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) { u = v = 0; return len(ap); }
    V3 bp = p - b;
    double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) { u = 1; v = 0; return len(bp); }
    double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) { double q = d1 - d3 > 0 ? d1 / (d1 - d3) : 0; u = q; v = 0; return len(p - (a + ab * q)); }
    V3 cp = p - c;
    double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) { u = 0; v = 1; return len(cp); }
    double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) { double q = d2 - d6 > 0 ? d2 / (d2 - d6) : 0; u = 0; v = q; return len(p - (a + ac * q)); }
    double va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) { double q = (d4 - d3) + (d5 - d6); q = q > 0 ? (d4 - d3) / q : 0; u = 1 - q; v = q; return len(p - (b + (c - b) * q)); }
    double k = va + vb + vc;
    k = k != 0 ? 1 / k : 0; u = vb * k; v = vc * k;
    return len(p - (a + ab * u + ac * v));
}

// The order of the triangles for the small memory of finished corners in the graphics chip.
static void order(uint32_t *ix, size_t n, size_t corners) {
    size_t nt = n / 3;
    if (nt < 3) return;
    std::vector<uint32_t> left(corners), start(corners + 1), list(n), old(ix, ix + n);
    for (size_t i = 0; i < n; i++) left[ix[i]]++;
    for (size_t i = 0; i < corners; i++) start[i + 1] = start[i] + left[i];
    { std::vector<uint32_t> at(start.begin(), start.end() - 1); for (size_t i = 0; i < n; i++) list[at[ix[i]]++] = (uint32_t)(i / 3); }
    std::vector<char> done(nt);
    std::vector<int> cache;
    const int SIZE = 16;
    auto score = [&](uint32_t v) { if (!left[v]) return -1.f; float s = 2.f / sqrtf((float)left[v]); for (size_t i = 0; i < cache.size() && i < SIZE; i++) if (cache[i] == (int)v) { s += i < 3 ? .75f : powf(1 - (i - 3) / (float)(SIZE - 3), 1.5f); break; } return s; };
    size_t out = 0, scan = 0;
    while (out < nt) {
        int best = -1;
        float bs = -1;
        for (int v : cache) for (uint32_t k = start[v]; k < start[v + 1]; k++) { uint32_t t = list[k]; if (done[t]) continue; float s = score(old[t * 3]) + score(old[t * 3 + 1]) + score(old[t * 3 + 2]); if (s > bs) { bs = s; best = (int)t; } }
        if (best < 0) { while (done[scan]) scan++; best = (int)scan; }
        done[best] = 1;
        for (int k = 0; k < 3; k++) {
            uint32_t v = old[best * 3 + k];
            ix[out * 3 + k] = v; left[v]--;
            auto i = std::find(cache.begin(), cache.end(), (int)v);
            if (i != cache.end()) cache.erase(i);
            cache.insert(cache.begin(), (int)v);
        }
        if (cache.size() > SIZE) cache.resize(SIZE);
        out++;
    }
}

void Model::thin() {
    const int nv = (int)c.size(), np = (int)part.size();
    std::vector<int> pos(nv);                                    // corners in one place with the same bones
    std::vector<V3> P;
    std::vector<std::vector<int>> wedge;                         // the corners at each place that are still used
    {
        std::map<std::vector<uint32_t>, int> known;
        for (int i = 0; i < nv; i++) {
            std::vector<uint32_t> k(3);
            for (int j = 0; j < 3; j++) { float f = c[i].p[j] + 0.f; memcpy(&k[j], &f, 4); }
            for (int j = 0; j < 4; j++) if (c[i].w[j]) k.push_back(c[i].b[j] << 8 | c[i].w[j]);
            std::sort(k.begin() + 3, k.end());
            auto q = known.emplace(k, (int)P.size());
            if (q.second) { P.push_back({c[i].p[0], c[i].p[1], c[i].p[2]}); wedge.emplace_back(); }
            pos[i] = q.first->second;
            wedge[pos[i]].push_back(i);
        }
    }
    const int n = (int)P.size();
    std::vector<Tri> tri;
    std::vector<std::vector<int>> ring(n);                       // triangles around each place
    std::vector<int> partOf(nv, -1);
    for (int p = 0; p < np; p++) for (uint32_t i = part[p].first; i + 2 < part[p].first + part[p].count; i += 3) {
        int a = ix[i], b = ix[i + 1], d = ix[i + 2];
        if (pos[a] == pos[b] || pos[b] == pos[d] || pos[a] == pos[d]) continue;
        tri.push_back({{a, b, d}, p, false});
    }
    size_t alive = tri.size();
    const size_t full = alive;
    if (full < 60) return;
    // a corner may serve several surfaces: what it stands for is asked for each surface by itself
    for (size_t t = 0; t < tri.size(); t++) for (int k = 0; k < 3; k++) ring[pos[tri[t].v[k]]].push_back((int)t);
    auto uv = [&](int v, int set) { const int16_t *q = set ? c[v].u : c[v].t; return std::pair<double, double>(q[0], q[1]); };
    std::vector<double> reach(nv), scale[2] = {std::vector<double>(nv), std::vector<double>(nv)};      // size of the surface around a corner; length on the surface for one step in the picture
    {
        std::vector<double> flat[2] = {std::vector<double>(nv), std::vector<double>(nv)}, area(nv);
        for (auto &t : tri) {
            double a = len(cross(P[pos[t.v[1]]] - P[pos[t.v[0]]], P[pos[t.v[2]]] - P[pos[t.v[0]]])) / 2;
            for (int k = 0; k < 3; k++) area[t.v[k]] += a / 3;
            for (int s = 0; s < 2; s++) {
                auto x = uv(t.v[0], s), y = uv(t.v[1], s), z = uv(t.v[2], s);
                double f = fabs((y.first - x.first) * (z.second - x.second) - (z.first - x.first) * (y.second - x.second)) / 2;
                for (int k = 0; k < 3; k++) flat[s][t.v[k]] += f / 3;
            }
        }
        for (int i = 0; i < nv; i++) { reach[i] = sqrt(area[i]); for (int s = 0; s < 2; s++) scale[s][i] = flat[s][i] > 1e-9 ? std::min(1., sqrt(area[i] / flat[s][i])) : 0; }
    }
    std::vector<Quad> Q(n);
    std::map<std::pair<int, int>, int> edges;
    for (auto &t : tri) {
        V3 a = P[pos[t.v[0]]], m = cross(P[pos[t.v[1]]] - a, P[pos[t.v[2]]] - a);
        double s = len(m);
        if (s > 0) { m = m * (1 / s); for (int k = 0; k < 3; k++) Q[pos[t.v[k]]].plane(m, -dot(m, a), s); }
        for (int k = 0; k < 3; k++) edges[{pos[t.v[k]], pos[t.v[(k + 1) % 3]]}]++;
    }
    for (auto &t : tri) for (int k = 0; k < 3; k++) {            // open edges hold their line
        int a = pos[t.v[k]], b = pos[t.v[(k + 1) % 3]], d = pos[t.v[(k + 2) % 3]];
        if (edges.count({b, a})) continue;
        V3 e = P[b] - P[a], m = unit(cross(cross(e, P[d] - P[a]), e));
        double w = dot(e, e) * 3;
        Q[a].plane(m, -dot(m, P[a]), w); Q[b].plane(m, -dot(m, P[a]), w);
    }
    // what each place stands for: corners of the full model, one entry for every surface they belong to
    struct Origin { int v, part; };
    std::vector<std::vector<Origin>> was(n);
    for (auto &t : tri) for (int k = 0; k < 3; k++) { auto &l = was[pos[t.v[k]]]; bool have = false; for (auto &o : l) have |= o.v == t.v[k] && o.part == t.part; if (!have) l.push_back({t.v[k], t.part}); }
    // loose pieces
    std::vector<int> piece(n);
    for (int i = 0; i < n; i++) piece[i] = i;
    auto root = [&](int i) { while (piece[i] != i) i = piece[i] = piece[piece[i]]; return i; };
    for (auto &t : tri) { int a = root(pos[t.v[0]]); for (int k = 1; k < 3; k++) piece[root(pos[t.v[k]])] = a; }
    std::vector<V3> lo(n, {1e30, 1e30, 1e30}), hi(n, {-1e30, -1e30, -1e30});
    std::vector<std::vector<int>> inPiece(n);
    for (int i = 0; i < n; i++) { int r = root(i); lo[r] = {std::min(lo[r].x, P[i].x), std::min(lo[r].y, P[i].y), std::min(lo[r].z, P[i].z)}; hi[r] = {std::max(hi[r].x, P[i].x), std::max(hi[r].y, P[i].y), std::max(hi[r].z, P[i].z)}; }
    for (size_t t = 0; t < tri.size(); t++) inPiece[root(pos[tri[t].v[0]])].push_back((int)t);
    double whole = 0;
    { V3 a{1e30, 1e30, 1e30}, b{-1e30, -1e30, -1e30}; for (auto &p : P) { a = {std::min(a.x, p.x), std::min(a.y, p.y), std::min(a.z, p.z)}; b = {std::max(b.x, p.x), std::max(b.y, p.y), std::max(b.z, p.z)}; } whole = len(b - a); }

    struct Step { double cost; int a, b, stamp; bool sure; bool operator<(const Step &o) const { return cost > o.cost; } };
    std::priority_queue<Step> heap;
    std::vector<int> stamp(n);
    std::vector<char> dead(n);
    std::vector<int> to;                                         // corner at a -> corner at b, as pairs
    // The corner at b that takes over from corner v at a for one surface: the picture must go on there as before.
    auto heir = [&](int v, int p, int a, int b) {
        int best = -1;
        double bc = 1e30;
        for (int w : wedge[b]) {
            bool same = false;
            for (int t : ring[b]) if (!tri[t].gone && tri[t].part == p && (tri[t].v[0] == w || tri[t].v[1] == w || tri[t].v[2] == w)) { same = true; break; }
            if (!same) continue;
            bool joined = false;                                 // they share a triangle
            for (int t : ring[a]) if (!tri[t].gone && tri[t].part == p) { bool x = false, y = false; for (int q : tri[t].v) { x |= q == v; y |= q == w; } joined |= x && y; }
            auto x = uv(v, 0), y = uv(w, 0);
            double q = joined ? 0 : 1e6 + hypot(x.first - y.first, x.second - y.second) * .01 + (3 - (c[v].n[0] * c[w].n[0] + c[v].n[1] * c[w].n[1] + c[v].n[2] * c[w].n[2]) / 16129.) * 4;
            if (q < bc) { bc = q; best = w; }
        }
        return best;
    };
    struct New { V3 p[3]; int v[3], part; };
    std::vector<New> fresh;
    auto plan = [&](int a, int b) -> bool {                      // what the triangles around a turn into; false: not possible
        fresh.clear(); to.clear();
        for (int t : ring[a]) {
            const Tri &T = tri[t];
            if (T.gone) continue;
            int k = pos[T.v[0]] == a ? 0 : pos[T.v[1]] == a ? 1 : 2;
            if (pos[T.v[(k + 1) % 3]] == b || pos[T.v[(k + 2) % 3]] == b) continue;
            int h = -1;
            for (size_t i = 0; i < to.size(); i += 3) if (to[i] == T.v[k] && to[i + 1] == T.part) h = to[i + 2];
            if (h < 0) { if ((h = heir(T.v[k], T.part, a, b)) < 0) return false; to.push_back(T.v[k]); to.push_back(T.part); to.push_back(h); }
            New f{{P[pos[T.v[0]]], P[pos[T.v[1]]], P[pos[T.v[2]]]}, {T.v[0], T.v[1], T.v[2]}, T.part};
            V3 was_ = cross(f.p[1] - f.p[0], f.p[2] - f.p[0]);
            f.p[k] = P[b]; f.v[k] = h;
            V3 now = cross(f.p[1] - f.p[0], f.p[2] - f.p[0]);
            double l0 = len(was_), l1 = len(now);
            if (l1 < 1e-14 || (l0 > 1e-14 && dot(was_, now) < .3 * l0 * l1)) return false;
            V3 m{0, 0, 0};
            for (int q : f.v) m = m + V3{(double)c[q].n[0], (double)c[q].n[1], (double)c[q].n[2]};
            if (dot(m, now) < 0 && dot(m, was_) >= 0) return false;
            fresh.push_back(f);
        }
        return true;
    };
    auto guess = [&](int a, int b) { double w = Q[a].w; return w > 0 ? sqrt(Q[a].at(P[b]) / w) : 0; };
    auto weigh = [&](int v, int bone) { double s = 0; for (int k = 0; k < 4; k++) if (c[v].b[k] == bone) s += c[v].w[k] / 255.; return s; };
    auto measure = [&](int a, int b) {                           // after plan(): the worst thing that happens to any corner of the full model around here
        for (int t : ring[b]) if (!tri[t].gone) {
            const Tri &T = tri[t];
            if (pos[T.v[0]] == a || pos[T.v[1]] == a || pos[T.v[2]] == a) continue;
            fresh.push_back({{P[pos[T.v[0]]], P[pos[T.v[1]]], P[pos[T.v[2]]]}, {T.v[0], T.v[1], T.v[2]}, T.part});
        }
        double worst = 0;
        for (int side = 0; side < 2; side++) for (auto &o : was[side ? b : a]) {
            const Corner &C = c[o.v];
            V3 p{C.p[0], C.p[1], C.p[2]}, m = unit({(double)C.n[0], (double)C.n[1], (double)C.n[2]});
            double least = 1e30;
            for (auto &f : fresh) {
                if (f.part != o.part) continue;
                double u, v, d = closest(p, f.p[0], f.p[1], f.p[2], u, v), w = 1 - u - v;
                if (d >= least) continue;
                double s2 = d * d;
                for (int s = 0; s < 2; s++) {
                    auto x = uv(o.v, s), q0 = uv(f.v[0], s), q1 = uv(f.v[1], s), q2 = uv(f.v[2], s);
                    double du = q0.first * w + q1.first * u + q2.first * v - x.first, dv = q0.second * w + q1.second * u + q2.second * v - x.second, sl = hypot(du, dv) * scale[s][o.v] * .2;
                    s2 += sl * sl;
                }
                V3 g{0, 0, 0};
                for (int k = 0; k < 3; k++) { const int8_t *q = c[f.v[k]].n; g = g + unit({(double)q[0], (double)q[1], (double)q[2]}) * (k ? k == 1 ? u : v : w); }
                double turn = len(unit(g) - m) * reach[o.v] * .25, pull = 0;
                s2 += turn * turn;
                for (int k = 0; k < 4; k++) if (C.w[k]) pull += fabs(C.w[k] / 255. - (weigh(f.v[0], C.b[k]) * w + weigh(f.v[1], C.b[k]) * u + weigh(f.v[2], C.b[k]) * v));
                pull *= len(p - P[b]) * .25;
                s2 += pull * pull;
                if ((c[f.v[0]].n[3] < 0) != (C.n[3] < 0)) s2 += reach[o.v] * reach[o.v] * .25;
                least = std::min(least, sqrt(s2));
            }
            if (least > 1e29) least = std::max(reach[o.v], len(p - P[b]) * .5);      // nothing of this surface is left here
            worst = std::max(worst, least);
            if (worst > whole) break;
        }
        return worst;
    };
    std::vector<int> near_;
    auto offer = [&](int a) {                                    // the best way to take place a out
        stamp[a]++;
        if (dead[a]) return;
        near_.clear();
        for (int t : ring[a]) if (!tri[t].gone) for (int q : tri[t].v) if (pos[q] != a) near_.push_back(pos[q]);
        std::sort(near_.begin(), near_.end()); near_.erase(std::unique(near_.begin(), near_.end()), near_.end());
        double bc = 1e30;
        int best = -1;
        std::vector<std::pair<double, int>> l;
        for (int b : near_) l.push_back({guess(a, b) + 1e-7 * len(P[b] - P[a]), b});
        std::sort(l.begin(), l.end());
        int tried = 0;
        for (auto &q : l) {                                      // the most promising ones are measured
            if (q.first >= bc || tried >= 5) break;
            if (!plan(a, q.second)) continue;
            tried++;
            double m = std::max(q.first, measure(a, q.second));
            if (m < bc) { bc = m; best = q.second; }
        }
        if (best >= 0) heap.push({bc, a, best, stamp[a], true});
    };
    for (int i = 0; i < n; i++) offer(i);
    std::vector<int> loose;
    for (int i = 0; i < n; i++) if (root(i) == i && !inPiece[i].empty() && len(hi[i] - lo[i]) < whole * .2) loose.push_back(i);
    std::sort(loose.begin(), loose.end(), [&](int a, int b) { return len(hi[a] - lo[a]) > len(hi[b] - lo[b]); });      // the smallest at the end
    double error = 0;
    size_t goal = (size_t)(full * .55);
    std::vector<std::vector<uint32_t>> lists;
    auto snap = [&] {
        Level l;
        l.error = (float)error;
        std::vector<uint32_t> all, one;
        for (int p = 0; p < np; p++) {
            one.clear();
            for (auto &t : tri) if (!t.gone && t.part == p) for (int q : t.v) one.push_back((uint32_t)q);
            if (!(part[p].bits & 0x80000000u)) order(one.data(), one.size(), nv);
            l.at.push_back((uint32_t)all.size()); l.at.push_back((uint32_t)one.size());
            all.insert(all.end(), one.begin(), one.end());
        }
        level.push_back(l); lists.push_back(all);
    };
    while (!heap.empty() || !loose.empty()) {
        double drop = loose.empty() ? 1e30 : len(hi[loose.back()] - lo[loose.back()]) * .5;
        if (!heap.empty() && heap.top().cost <= drop) {
            Step s = heap.top();
            heap.pop();
            if (dead[s.a] || s.stamp != stamp[s.a] || dead[s.b]) continue;
            if (s.cost > whole * .12) break;
            if (!plan(s.a, s.b)) continue;
            error = std::max(error, s.cost);
            const int a = s.a, b = s.b;
            for (int t : ring[a]) {
                Tri &T = tri[t];
                if (T.gone) continue;
                int k = pos[T.v[0]] == a ? 0 : pos[T.v[1]] == a ? 1 : 2;
                if (pos[T.v[(k + 1) % 3]] == b || pos[T.v[(k + 2) % 3]] == b) { T.gone = true; alive--; continue; }
                for (size_t i = 0; i < to.size(); i += 3) if (to[i] == T.v[k] && to[i + 1] == T.part) { T.v[k] = to[i + 2]; break; }
                ring[b].push_back(t);
            }
            ring[a].clear(); dead[a] = 1;
            Q[b].add(Q[a]);
            was[b].insert(was[b].end(), was[a].begin(), was[a].end()); was[a].clear(); was[a].shrink_to_fit();
            auto &r = ring[b];
            r.erase(std::remove_if(r.begin(), r.end(), [&](int t) { return tri[t].gone; }), r.end());
            std::vector<int> again{b};
            for (int t : r) for (int q : tri[t].v) again.push_back(pos[q]);
            std::sort(again.begin(), again.end()); again.erase(std::unique(again.begin(), again.end()), again.end());
            for (int q : again) offer(q);
        } else if (!loose.empty() && drop < whole * .12) {       // a loose piece that small is left out altogether
            int r = loose.back();
            loose.pop_back();
            bool any = false;
            for (int t : inPiece[r]) if (!tri[t].gone) { tri[t].gone = true; alive--; any = true; for (int q : tri[t].v) dead[pos[q]] = 1; }
            if (any) error = std::max(error, drop);
        } else break;
        if (alive <= goal) {
            snap();
            if (alive < 24 || level.size() >= 7) break;
            goal = (size_t)(alive * .55);
        }
    }
    if (alive < goal * 1.5 && alive && (level.empty() || alive < lists.back().size() / 3 * .8)) snap();
    // corners that the coarse ones use come first
    place.assign(nv, 0xFFFF);
    std::vector<char> have(nv);
    uint32_t next = 0;
    for (size_t l = lists.size(); l--; ) for (uint32_t v : lists[l]) if (!have[v]) { have[v] = 1; place[v] = (uint16_t)next++; }
    for (uint16_t v : ix) if (!have[v]) { have[v] = 1; place[v] = (uint16_t)next++; }
    for (int v = 0; v < nv; v++) if (!have[v]) place[v] = (uint16_t)next++;
    for (uint16_t v : ix) out.push_back(place[v]);
    for (size_t l = 0; l < lists.size(); l++) { for (size_t k = 0; k < level[l].at.size(); k += 2) level[l].at[k] += (uint32_t)out.size(); for (uint32_t v : lists[l]) out.push_back(place[v]); }
}

int main(int argc, char **argv) {
    if (argc < 3) return 1;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    uint32_t n = 0;
    fread(&n, 4, 1, f);
    std::vector<Model> m(n);
    for (auto &q : m) {
        uint32_t h[3];
        if (fread(h, 4, 3, f) != 3) return 3;
        q.c.resize(h[0]); q.ix.resize(h[1]); q.part.resize(h[2]);
        fread(q.c.data(), 36, h[0], f); fread(q.ix.data(), 2, h[1], f); fread(q.part.data(), 12, h[2], f);
    }
    fclose(f);
    std::atomic<size_t> next{0};
    std::vector<std::thread> t;
    for (int k = argc > 3 ? atoi(argv[3]) : 3; k--; ) t.emplace_back([&] { for (size_t i; (i = next++) < m.size(); ) m[i].thin(); });
    for (auto &q : t) q.join();
    if (!(f = fopen(argv[2], "wb"))) return 4;
    for (auto &q : m) {
        uint32_t h[2] = {(uint32_t)q.level.size(), (uint32_t)q.out.size()};
        fwrite(h, 4, 2, f);
        if (!h[0]) continue;
        fwrite(q.place.data(), 2, q.place.size(), f);
        for (auto &l : q.level) { fwrite(&l.error, 4, 1, f); fwrite(l.at.data(), 4, l.at.size(), f); }
        fwrite(q.out.data(), 2, q.out.size(), f);
    }
    return fclose(f) ? 5 : 0;
}
