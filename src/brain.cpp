#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O3,associative-math,no-signed-zeros,no-trapping-math")       // three times faster than O2
#endif
#include "brain.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace brain {

// ---------------------------------------------------------------- the script's variables
// The map writes Chinese names as their bytes in hex; here they are spelled out again.
static std::string readable(const std::string &s) {
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string t = s, o;
    for (size_t i = 1; i + 6 < t.size() + 1; i++) if (t[i] == 'e' && t[i - 1] == '_' && i + 5 < t.size() && t[i + 1] >= '3' && t[i + 1] <= '9') { bool all = true; for (int k = 2; k < 6; k++) all = all && hex(t[i + k]) >= 0; if (all) t[i] = 'E'; }
    for (size_t i = 0; i < t.size(); ) {
        if (t[i] == 'E' && i + 5 < t.size() && t[i + 1] >= '3' && t[i + 1] <= '9') {
            int v[6]; bool all = true;
            for (int k = 0; k < 6; k++) { v[k] = hex(t[i + k]); all = all && v[k] >= 0; }
            if (all && (v[2] & 12) == 8 && (v[4] & 12) == 8) { for (int k = 0; k < 6; k += 2) o += (char)(v[k] << 4 | v[k + 1]); i += 6; continue; }
        }
        o += t[i++];
    }
    return o;
}
int Map::var(const char *name) {
    auto i = at.find(name);
    if (i == at.end()) { good = false; h.log.push_back(std::string("brain: the map has no ") + name); return 0; }
    return i->second;
}
int Map::field(const char *type, const char *name, int *size) {
    for (auto &s : h.vm.structs) if (s.name == type || readable(s.name) == type) {
        if (size) *size = s.size;
        if (!*name) return 0;
        for (auto &f : s.f) if (f.name == name || readable(f.name) == name) return f.off;
    }
    good = false; h.log.push_back(std::string("brain: the map has no ") + type + "." + name);
    return 0;
}
Map::Map(Host &host) : h(host) {
    for (auto &g : h.vm.globalAt) at.emplace(readable(g.first), g.second);
    const char *C = "gs_CardObject", *X = "gs_选择对话框", *O = "gs_选项";
    cIndex = field(C, "lv_index", &cardSize); cName = field(C, "lv_name"); cRace = field(C, "lv_race"); cStar = field(C, "lv_star"); cEffects = field(C, "lv_effects"); cEffect = field(C, "lv_effect");
    cUnits = field(C, "lv_units"); cUnit = field(C, "lv_unitType"); cGhost = field(C, "lv_unitType2"); cIdent = field(C, "lv_Identify"); cGold = field(C, "lv_evolved"); cVoid = field(C, "lv_unitType3"); cPlace = field(C, "lv_location2");
    for (int i = 0; i < 6; i++) cCustom[i] = field(C, ("lv_customValue" + std::to_string(i + 1)).c_str());
    bOptions = field(X, "lv_所有选项", &boxSize); bCount = field(X, "lv_选项数量"); bBelow = field(X, "lv_下方触发器");
    oKind = field(O, "lv_类型", &optSize); oWhom = field(O, "lv_受影响值"); oValue = field(O, "lv_值"); oTitle = field(O, "lv_标题"); oMouse = field(O, "lv_接受鼠标");
    uName = field("gs_卡牌升级", "lv_升级名称", &upSize); hId = field("gs_玩家角色类", "lv_角色id", &heroSize);
    board = var("gv_cards_of_players"); cards = var("gv_已设计的卡牌模板"); shop = var("gv_card_templates_of_players_in_shop"); boxes = var("gv_所有选择对话框"); box = var("gv_当前有效的选择对话框索引"); shown = var("gv_选择对话框");
    placing = var("gv_选择场上位置中"); placeSet = var("gv_选择场上位置按钮设定"); money = var("gv_玩家的晶体矿数"); gas = var("gv_玩家的瓦斯数"); level = var("gv_玩家的酒馆等级"); levelCost = var("gv_玩家的升级费用"); gasCost = var("gv_玩家升级需要的瓦斯数");
    limit = var("gv_卡牌的升级数量的当前上限"); life = var("gv_playerHP"); hero = var("gv_HeroOfPlayer"); heroes = var("gv_所有已设计的玩家角色"); banned = var("gv_角色技能已禁用"); heroOff = var("gv_暂时禁用角色技能按钮"); number = var("gv_heroCountOfEachPlayer");
    freeRefresh = var("gv_玩家免费刷新次数"); refreshCost = var("gv_玩家主动刷新陈列商品需要晶体矿数"); locked = var("gv_陈列商品被锁定"); stopRefresh = var("gv_阻止玩家刷新"); queue = var("gv_PlayerQueue"); outcome = var("gv_上轮胜负情况");
    for (const char *n : {"陆战队员", "矿骡", "阿巴瑟", "执政官", "雷诺", "斯旺", "雷神", "蒙斯克", "机械哨兵", "医疗兵", "德哈卡", "飞龙", "凯瑞甘Z", "幽灵", "大力神新", "先知", "斯托科夫", "亚顿之矛新", "阿拉纳克", "火蝠", "行星要塞2", "飞蛇2", "虚空辉光舰", "维京战机", "狂热者", "星港"}) { auto i = at.find(std::string("ge_角色id_") + n); if (i != at.end()) active.insert(h.vm.mem[i->second]); }
    round = var("gv_回合数"); phase = var("gv_游戏阶段"); rank = var("gv_玩家最终名次"); ups = var("gv_所有卡牌升级"); extra = var("gv_献祭卡牌额外资源"); lastLoss = var("gv_玩家的上次扣除生命值");
    auto maybe = [&](const char *type, const char *name, int *size) {             // a field the rules for heroes can do without
        for (auto &s : h.vm.structs) if (s.name == type || readable(s.name) == type) { if (size) *size = s.size; for (auto &f : s.f) if (f.name == name || readable(f.name) == name) return f.off; }
        return -1;
    };
    cIdent2 = maybe(C, "lv_Identify2", nullptr); cSpecial = maybe(C, "lv_specialString", nullptr); bTrig = maybe(X, "lv_执行选择触发器", nullptr);
    adunKind = maybe("gs_亚顿之矛兑换内容", "lv_类型", &adunSize); adunValue = maybe("gs_亚顿之矛兑换内容", "lv_值", nullptr); adunCost = maybe("gs_亚顿之矛兑换内容", "lv_费用", nullptr);
}
int Map::opt(const char *name) const { auto i = at.find(name); return i == at.end() ? -1 : i->second; }
int Map::cost(int32_t unit) {
    if (unit <= 0) return 0;
    auto i = costs.find(unit);
    if (i != costs.end()) return i->second;
    auto f = h.vm.funcId.find("UnitTypeGetCost");
    int c = 0;
    gx::Thread t;
    if (f != h.vm.funcId.end() && h.vm.bound[f->second]) for (int k : {h.C("c_unitCostMinerals"), h.C("c_unitCostVespene")}) { int32_t a[2] = {unit, k}; c += h.vm.bound[f->second](h.vm, t, a); }
    return costs[unit] = c;
}
int Map::worth(int card) {
    int n = std::min(200, m(card + cUnits)), s = 0;
    for (int i = 1; i <= n; i++) if (!m(card + cGhost + i)) s += cost(m(card + cUnit + i));
    return s;
}
int Map::total(int p) {
    int s = 0;
    for (int i = 1; i <= 7; i++) if (m(cardOf(p, i) + cIndex)) s += worth(cardOf(p, i)) + m(extra + p * 8 + i) / 4096;
    return s;
}

// ---------------------------------------------------------------- the network
static float half(uint16_t h) {
    uint32_t s = (h & 0x8000u) << 16, e = h >> 10 & 31, f = h & 1023, r;
    if (!e) { float v = f * (1.0f / 16777216); return s ? -v : v; }
    r = s | (e == 31 ? 255u << 23 : (e + 112) << 23) | f << 13;
    float v; memcpy(&v, &r, 4); return v;
}
bool Net::load(const std::string &file) {
    std::vector<uint8_t> b;
    FILE *f = openData(file.c_str());
    if (!f) return false;
    fseek(f, 0, SEEK_END); b.resize((size_t)ftell(f)); fseek(f, 0, SEEK_SET);
    bool ok = fread(b.data(), 1, b.size(), f) == b.size();
    fclose(f);
    return ok && load(b);
}
// "TVN1", width, heads, layers, inner width, version of what is seen, bits per number, names (length, text), numbers
bool Net::load(const std::vector<uint8_t> &b) {
    size_t at = 4;
    auto u = [&](int n) { uint32_t v = 0; if (at + n <= b.size()) memcpy(&v, &b[at], n); at += n; return v; };
    if (b.size() < 64 || memcmp(b.data(), "TVN1", 4)) return false;
    d = u(4); heads = u(4); layers = u(4); ff = u(4);
    uint32_t seen = u(4), bits = u(4), n = u(4);
    if (seen != CF * 1000 + GF || d < 8 || d > 256 || d % 8 || heads < 1 || d % heads || layers > 8 || ff > 1024 || n > 1024) return false;
    names.clear(); id.clear();
    for (uint32_t i = 0; i < n; i++) { uint32_t k = u(2); if (at + k > b.size()) return false; names.emplace_back((const char *)&b[at], k); at += k; id.emplace(names.back(), (int)i); }
    size_t want = (size_t)(n + 100 + SLOTS + 4 + n) * d + (CF + 1 + GF + 1) * d + (d + 1) * (8 + 2 + 2 + 3 + 1) + 2 * d;
    want += (size_t)layers * (2 * d + (size_t)(d + 1) * 3 * d + (size_t)(d + 1) * d + 2 * d + (size_t)(d + 1) * ff + (size_t)(ff + 1) * d);
    if (at + want * bits / 8 != b.size()) return false;
    w.resize(want);
    for (size_t i = 0; i < want; i++) if (bits == 32) memcpy(&w[i], &b[at + i * 4], 4); else { uint16_t x; memcpy(&x, &b[at + i * 2], 2); w[i] = half(x); }
    const float *p = w.data();
    auto take = [&](const float *&q, size_t k) { q = p; p += k; };
    take(emb, n * d); take(heroEmb, 100 * d); take(placeEmb, SLOTS * d); take(kindEmb, 4 * d); take(upEmb, n * d);
    take(cardIn, CF * d); take(cardB, d); take(glob, GF * d); take(globB, d);
    take(headG, d * 8); take(headGB, 8); take(headS, d * 2); take(headSB, 2); take(headK, d * 2); take(headKB, 2); take(headB, d * 3); take(headBB, 3); take(headO, d); take(headOB, 1);
    take(ln, d); take(lnB, d);
    l.resize(layers);
    for (auto &y : l) {
        take(y.ln1, d); take(y.ln1b, d); take(y.qkv, d * 3 * d); take(y.qkvb, 3 * d); take(y.out, d * d); take(y.outb, d);
        take(y.ln2, d); take(y.ln2b, d); take(y.f1, d * ff); take(y.f1b, ff); take(y.f2, ff * d); take(y.f2b, d);
    }
    return true;
}
// o[0..no) += x[0..ni) * W, W by rows of inputs
static void mul(const float *__restrict x, int ni, const float *__restrict W, int no, float *__restrict o) {
    int i = 0;
    for (; i + 4 <= ni; i += 4) {
        float a = x[i], b = x[i + 1], c = x[i + 2], e = x[i + 3];
        if (a == 0 && b == 0 && c == 0 && e == 0) continue;
        const float *A = W + (size_t)i * no, *B = A + no, *C = B + no, *D = C + no;
        for (int j = 0; j < no; j++) o[j] += a * A[j] + b * B[j] + c * C[j] + e * D[j];
    }
    for (; i < ni; i++) if (x[i] != 0) { const float *A = W + (size_t)i * no; float a = x[i]; for (int j = 0; j < no; j++) o[j] += a * A[j]; }
}
static void norm(const float *__restrict x, const float *g, const float *b, int d, float *__restrict o) {
    float s = 0, v = 0;
    for (int i = 0; i < d; i++) s += x[i];
    s /= d;
    for (int i = 0; i < d; i++) v += (x[i] - s) * (x[i] - s);
    float k = 1 / std::sqrt(v / d + 1e-5f);
    for (int i = 0; i < d; i++) o[i] = (x[i] - s) * k * g[i] + b[i];
}
static inline float quick(float x) {                                             // e to the x, good to six digits
    x = std::max(-80.0f, std::min(80.0f, x)) * 1.44269504f;
    float f = std::floor(x), r = x - f;
    int32_t e = ((int32_t)f + 127) << 23;
    float p; memcpy(&p, &e, 4);
    return p * (1.0f + r * (0.6931472f + r * (0.2402265f + r * (0.0555033f + r * (0.0096784f + r * 0.0012405f + r * r * 0.0000f)))));
}
void Net::run(const Seen &s, float out[ACTIONS]) const {
    for (int i = 0; i < ACTIONS; i++) out[i] = -1e9f;
    int who[SLOTS], n = 0, wh = d / heads;
    for (int i = 0; i < SLOTS; i++) if (s.there >> i & 1) who[n++] = i;
    std::vector<float> buf((size_t)n * d * 2 + (size_t)n * 3 * d + (size_t)n * n + d + ff + 64);
    float *h = buf.data(), *a = h + n * d, *q = a + n * d, *att = q + n * 3 * d, *t = att + n * n, *f = t + d;
    auto add = [&](float *o, const float *x) { for (int j = 0; j < d; j++) o[j] += x[j]; };
    for (int k = 0; k < n; k++) {
        int i = who[k];
        float *o = h + k * d;
        add(o, placeEmb + i * d);
        if (!i) { add(o, globB); add(o, heroEmb + (s.card[0] % 100) * d); mul(s.g, GF, glob, d, o); continue; }
        int kind = i < SHOP ? 0 : i < STORED ? 1 : i < OPTION ? 2 : 3;
        add(o, kindEmb + kind * d); add(o, cardB);
        if (s.card[i] < names.size()) add(o, emb + s.card[i] * d);
        if (!kind) for (int u : s.ups[i]) if (u && u < (int)names.size()) add(o, upEmb + u * d);
        mul(s.f[i], CF, cardIn, d, o);
    }
    for (auto &y : l) {
        for (int k = 0; k < n; k++) {
            norm(h + k * d, y.ln1, y.ln1b, d, t);
            float *o = q + k * 3 * d;
            memcpy(o, y.qkvb, 3 * d * sizeof(float));
            mul(t, d, y.qkv, 3 * d, o);
        }
        const float sc = 1 / std::sqrt((float)wh);
        for (int e = 0; e < heads; e++) {
            for (int k = 0; k < n; k++) {
                const float *qq = q + k * 3 * d + e * wh;
                float *r = att + k * n, top = -1e30f, sum = 0;
                for (int m = 0; m < n; m++) { const float *kk = q + m * 3 * d + d + e * wh; float z = 0; for (int j = 0; j < wh; j++) z += qq[j] * kk[j]; r[m] = z * sc; top = std::max(top, r[m]); }
                for (int m = 0; m < n; m++) { r[m] = quick(r[m] - top); sum += r[m]; }
                float *o = a + k * d + e * wh;
                for (int j = 0; j < wh; j++) o[j] = 0;
                for (int m = 0; m < n; m++) { const float *v = q + m * 3 * d + 2 * d + e * wh; float z = r[m] / sum; for (int j = 0; j < wh; j++) o[j] += z * v[j]; }
            }
        }
        for (int k = 0; k < n; k++) {
            float *o = h + k * d;
            add(o, y.outb); mul(a + k * d, d, y.out, d, o);
            norm(o, y.ln2, y.ln2b, d, t);
            memcpy(f, y.f1b, ff * sizeof(float)); mul(t, d, y.f1, ff, f);
            for (int j = 0; j < ff; j++) f[j] = f[j] > 0 ? f[j] : 0;
            add(o, y.f2b); mul(f, ff, y.f2, d, o);
        }
    }
    float r[8];
    auto head = [&](const float *W, const float *b, int no) { for (int j = 0; j < no; j++) r[j] = b[j]; mul(t, d, W, no, r); };
    for (int k = 0; k < n; k++) {
        int i = who[k];
        norm(h + k * d, ln, lnB, d, t);
        if (!i) { head(headG, headGB, 8); for (int j = 0; j < 8; j++) out[j] = r[j]; }
        else if (i < SHOP) { head(headB, headBB, 3); out[A_SELL + i - BOARD] = r[0]; out[A_UPGRADE + i - BOARD] = r[1]; out[A_PLACE + i - BOARD] = r[2]; }
        else if (i < STORED) { head(headS, headSB, 2); out[A_BUY + i - SHOP] = r[0]; out[A_STORE + i - SHOP] = r[1]; }
        else if (i < OPTION) { head(headK, headKB, 2); out[A_ENTER + i - STORED] = r[0]; out[A_SELLSTORED + i - STORED] = r[1]; }
        else { head(headO, headOB, 1); out[A_CHOOSE + i - OPTION] = r[0]; }
    }
    for (int i = 0; i < ACTIONS; i++) if (!(s.may >> i & 1)) out[i] = -1e9f;
}

// ---------------------------------------------------------------- what a player sees
Brain::Brain(Host &host) : h(host), map(host) {}
int Brain::nameId(int32_t text, const Net *n) {
    if (text <= 0 || !n) return 0;
    if (idsOf != n) { ids.clear(); idsOf = n; }
    auto i = ids.find(text);
    if (i != ids.end()) return i->second;
    auto j = n->id.find(h.vm.cstr(text));
    return ids[text] = j == n->id.end() ? 0 : j->second;
}
void Brain::news(int p) {
    Player &q = pl[p];
    int r = map.m(map.round);
    if (q.round == r) return;
    q.round = r; q.steps = q.refreshes = 0; q.stuck = 0; q.last = -1; q.heroOpen = q.heroDone = false; q.heroUses = 0;
    q.outcome = map.m(map.outcome + p);
    int life = map.m(map.life + p);
    q.lifeLost = r > 1 ? std::max(0, q.life - life) : 0;
    q.life = life;
    for (int i = 1; i <= 7; i++) {
        int c = map.cardOf(p, i), t = map.m(c + map.cIndex), v = t ? map.worth(c) : 0;
        q.grew[i] = t && q.stood[i] == t ? std::max(0, v - q.was[i]) : 0;
        q.stood[i] = t; q.was[i] = v;
    }
}
static float lg(double v) { return (float)(std::log(1 + std::max(0.0, v)) / 10); }
static const int USUAL[] = {300, 300, 500, 900, 1500, 2400, 3600, 5200, 7600, 10000, 12700, 16000, 19600, 23500, 27800, 31200, 35000, 39000, 43000, 47000, 51000};       // army of an average player at the start of a round
void Brain::see(int p, Seen &s, const Net *net) {
    news(p);
    const Player &q = pl[p];
    Map &M = map;
    auto m = [&](int a) { return h.vm.mem[a]; };
    s = Seen();
    int money = m(M.money + p), gas = m(M.gas + p), level = m(M.level + p), up = m(M.levelCost + p), fresh = m(M.refreshCost + p), gratis = m(M.freeRefresh + p), need = m(M.gasCost + p), most = m(M.limit + p), round = m(M.round), life = m(M.life + p);
    int cards = 0, stored = 0, offers = 0, gold = 0, value[8] = {}, total = 0, race[12] = {};
    for (int i = 1; i <= 7; i++) {
        int c = M.cardOf(p, i);
        if (!m(c + M.cIndex)) continue;
        cards++; gold += m(c + M.cGold) != 0; value[i] = M.worth(c) + m(M.extra + p * 8 + i) / 4096; total += value[i];
        int r = m(c + M.cRace); if (r >= 0 && r < 12) race[r]++;
    }
    auto card = [&](int slot, int c, int t, int v) {                             // t: number of the card's plan, 0 when it has none
        float *f = s.f[slot];
        s.there |= 1u << slot;
        s.card[slot] = (uint8_t)nameId(m(c + M.cName), net);
        int r = m(c + M.cRace), units = std::min(200, m(c + M.cUnits)), same = 0, kept = 0, shiny = 0, ghosts = 0, free = 0;
        for (int i = 1; i <= 7; i++) { int b = M.cardOf(p, i); if (t > 0 && m(b + M.cIndex) == t) { if (m(b + M.cGold)) shiny++; else if (m(b + M.cIdent) != 5 && m(b + M.cIdent) != 7) same++; } }
        for (int i = 9; i <= 14; i++) if (t > 0 && m(M.offer(p, i)) == t) kept++;
        for (int i = 1; i <= units; i++) { if (m(c + M.cGhost + i)) ghosts++; else if (!M.cost(m(c + M.cUnit + i))) free++; }
        f[0] = m(c + M.cStar) / 6.0f; f[1 + (r >= 0 && r < 4 ? r : 4)] = 1;
        f[6] = lg(v); f[7] = std::min(2.0f, v / (total + 500.0f)); f[11] = units / 20.0f;
        f[12] = same / 2.0f; f[13] = kept / 2.0f; f[14] = slot >= SHOP && same >= 2;
        int id = m(c + M.cIdent);
        f[15] = id == 2; f[16] = id == 9; f[17] = id == 6; f[18] = id == 5 || id == 7;
        f[25] = free / 6.0f; f[26] = m(c + M.cVoid) != 0; f[27] = r >= 0 && r < 12 ? race[r] / 7.0f : 0; f[28] = shiny > 0; f[30] = money >= 3; f[31] = ghosts / 10.0f;
        return same;
    };
    bool on = m(M.phase) == 2, placing = m(M.placing + p) != 0;
    int dialog = m(M.shown + p), b = m(M.box + p);
    bool choosing = !placing && dialog > 0 && dialog < (int)h.dialogs.size() && h.dialogs[dialog].alive && (h.dialogs[dialog].vis >> p & 1) && b > 0 && b <= 30;
    auto allow = [&](int a) { s.may |= 1ull << a; };
    bool shop = on && !placing && !choosing;
    int price = 3;                                                               // a card costs 3, the Liberator's forms change that
    { int x = m(M.hero + p * 5 + 1), id = x > 0 && x <= 90 ? m(M.heroes + x * M.heroSize + M.hId) : -1; const std::string &n = heroRules(p) && id >= 0 ? heroName(id) : std::string(); if (n == "解放者战机模式") price = 4; if (n == "解放者防卫模式") price = 2; }
    s.there = 1;
    for (int i = 1; i <= 7; i++) {
        int c = M.cardOf(p, i), slot = BOARD + i - 1, t = m(c + M.cIndex);
        float *f = s.f[slot];
        if (t) {
            card(slot, c, t, value[i]);
            int n = std::max(0, std::min(10, m(c + M.cEffects)));
            f[8] = m(c + M.cGold) != 0; f[9] = n / 5.0f; f[10] = n < most;
            for (int k = 0; k < std::min(n, (int)UPS); k++) { int e = m(c + M.cEffect + k + 1); if (e > 0 && e <= 100) s.ups[slot][k] = (uint8_t)nameId(m(M.ups + e * M.upSize + M.uName), net); }
            f[19] = lg(q.grew[i]); f[20] = std::min(2.0f, q.grew[i] / (value[i] + 100.0f));
            for (int k = 0; k < 4; k++) { int x = m(c + M.cCustom[k]); f[21 + k] = std::max(-3.0f, std::min(3.0f, (x < 0 ? -1 : 1) * (float)std::log(1.0 + std::abs((double)x)) / 4)); }
            if (shop) { allow(A_SELL + i - 1); if (gas >= need && n < most) allow(A_UPGRADE + i - 1); }
        } else if (placing) s.there |= 1u << slot;                               // an empty place can be chosen too
        f[29] = i / 7.0f;
        if (placing && m(M.placeSet + p * 8 + i)) allow(A_PLACE + i - 1);
    }
    for (int i = 9; i <= 14; i++) if (m(M.offer(p, i))) stored++;
    for (int i = 1; i <= 14; i++) {
        int t = m(M.offer(p, i)), slot = i <= 8 ? SHOP + i - 1 : STORED + i - 9;
        if (t <= 0 || t > 200) continue;
        int c = M.templ(t), id = m(c + M.cIdent), same = card(slot, c, t, M.worth(c));
        if (i <= 8) offers++;
        if (!shop) continue;
        bool fits = same >= 2 || (id == 2 ? cards > 0 : cards < 7);
        if (i <= 8) { if (money >= price) { if (fits) allow(A_BUY + i - 1); if (stored < 6) allow(A_STORE + i - 1); } }
        else if (id != 9) { if (fits) allow(A_ENTER + i - 9); allow(A_SELLSTORED + i - 9); }
    }
    bool skip = false;
    if (choosing) {
        int x = M.boxes + (p * 31 + b) * M.boxSize, n = std::min(7, m(x + M.bCount));
        skip = m(x + M.bBelow) != 0;
        for (int i = 1; i <= n; i++) {
            int o = x + M.bOptions + i * M.optSize, kind = m(o + M.oKind), v = m(o + M.oValue), slot = OPTION + i - 1;
            if ((kind == 1 || kind == 2) && v > 0 && v <= 200) card(slot, M.templ(v), v, M.worth(M.templ(v)));
            else {
                s.there |= 1u << slot;
                s.card[slot] = (uint8_t)nameId(kind == 3 && v > 0 && v <= 100 ? m(M.ups + v * M.upSize + M.uName) : m(o + M.oTitle), net);
                s.f[slot][kind == 3 ? 21 : 22] = 1;
                if (kind == 3) for (int k = 1; k <= 7; k++) { int c = M.cardOf(p, k); if (m(c + M.cIndex) && m(c + M.cPlace) == m(o + M.oWhom)) { int keep = s.card[slot]; card(slot, c, 0, value[k]); s.card[slot] = (uint8_t)keep; s.f[slot][9] = m(c + M.cEffects) / 5.0f; s.f[slot][29] = k / 7.0f; } }
            }
            if (on && m(o + M.oMouse)) allow(A_CHOOSE + i - 1);
        }
        if (on && skip) allow(A_SKIP);
    }
    int alive = 0, better = 0, foe = 0;
    for (int i = 1; i <= 8; i++) { int x = m(M.life + i); if (x > 0) alive++; if (x > life) better++; }
    for (int i = 1; i <= 8; i++) if (m(M.queue + i) == p) foe = m(M.queue + (i & 1 ? i + 1 : i - 1));
    bool power = false;
    for (int k = 1; k <= 2; k++) if (k <= m(M.number + p) && shop && !q.heroDone) {
        int x = m(M.hero + p * 5 + k), id = x > 0 && x <= 90 ? m(M.heroes + x * M.heroSize + M.hId) : -1;
        if (id >= 0 && M.active.count(id) && !m(M.banned + p * 5 + k) && !m(M.heroOff) && !ruled(p, id)) { power = true; allow(A_HERO + k - 1); }     // skills the rules for heroes take are not the network's
    }
    { int x = m(M.hero + p * 5 + 1); s.card[0] = x > 0 && x <= 90 ? (uint8_t)std::max(0, std::min(99, m(M.heroes + x * M.heroSize + M.hId))) : 0; }
    bool locked = m(M.locked + p) != 0, canFresh = (gratis > 0 || money >= fresh) && !m(M.stopRefresh + p) && q.refreshes < 40;
    if (shop) {
        allow(A_END);
        if (level < 6 && money >= up) allow(A_TAVERN);
        if (canFresh) allow(A_REFRESH);
        if (!locked && offers) allow(A_LOCK);
    }
    s.may &= ~q.stuck;
    if (!s.may) allow(A_END);
    float *g = s.g;
    g[std::max(0, std::min(17, round - 1))] = 1; g[18] = round / 20.0f; g[19] = std::min(money, 20) / 10.0f; g[20] = gas / 6.0f; g[21 + std::max(0, std::min(5, level - 1))] = 1; g[27] = up / 12.0f; g[28] = level < 6 && money >= up;
    g[29] = fresh / 2.0f; g[30] = std::min(gratis, 10) / 5.0f; g[31] = life / 100.0f; g[32] = alive / 8.0f; g[33] = better / 7.0f; g[34] = cards / 7.0f; g[35] = stored / 6.0f; g[36] = offers / 8.0f; g[37] = locked; g[38] = q.steps / 60.0f; g[39] = q.refreshes / 15.0f;
    g[40] = lg(total); g[41] = (float)std::max(-2.0, std::min(2.0, std::log((total + 200.0) / USUAL[std::max(0, std::min(20, round))]))); g[42] = placing; g[43] = choosing; g[44] = skip;
    if (q.outcome >= 1 && q.outcome <= 3) g[44 + q.outcome] = 1;
    g[48] = q.lifeLost / 20.0f; g[49] = foe >= 1 && foe <= 8 ? m(M.life + foe) / 100.0f : 0; g[50] = money >= 3; g[51] = money >= 6; g[52] = gas >= need; g[53] = need / 3.0f; g[54] = gold / 7.0f; g[55] = power;
}
static uint64_t print(Brain &B, int p, bool goods = false) {                                          // changes whenever an action has done something
    auto &M = B.map; auto &v = B.h.vm.mem;
    uint64_t x = 1469598103934665603ull;
    auto add = [&](int32_t y) { x = (x ^ (uint32_t)y) * 1099511628211ull; };
    for (int a : {M.money, M.gas, M.level, M.freeRefresh, M.life}) add(v[a + p]);
    if (!goods) for (int a : {M.locked, M.shown, M.box, M.placing}) add(v[a + p]);
    for (int i = 1; i <= 14; i++) add(v[M.offer(p, i)]);
    for (int i = 1; i <= 7; i++) { int c = M.cardOf(p, i); for (int f : {M.cIndex, M.cUnits, M.cEffects, M.cGold, M.cCustom[0]}) add(v[c + f]); }
    for (int k = 0; k < 5; k++) add(v[M.banned + p * 5 + k]);
    return x;
}
int Brain::think(int p, int net, double heat) {
    if (p < 1 || p > 8 || net < 1 || net > (int)nets.size() || !nets[net - 1]) return -1;
    const Net &n = *nets[net - 1];
    news(p);
    Player &q = pl[p];
    uint64_t now = print(*this, p);
    if (q.last >= 0 && now == q.state) q.stuck |= 1ull << q.last; else q.stuck = 0;
    q.state = now;
    Seen s;
    see(p, s, &n);
    if (q.heroOpen && s.g[42] == 0 && s.g[43] == 0) {              // back in the shop after a hero skill: did it do anything?
        q.heroOpen = false;
        if (print(*this, p, true) == q.heroState || q.heroUses >= 8) { q.heroDone = true; s.may &= ~(7ull << A_HERO); s.g[55] = 0; }
    }
    if (s.g[43] != 0) {                                            // something is offered: after three answers without effect only those not yet given
        uint64_t goods = print(*this, p, true);
        if (goods == q.boxState && (q.last == A_SKIP || q.last >= A_CHOOSE)) { q.same++; q.tried |= 1ull << q.last; } else q.same = 0, q.tried = 0;
        q.boxState = goods;
        if (q.same >= 3) { if (s.may & ~q.tried) s.may &= ~q.tried; else q.tried = 0; }
    } else q.same = 0, q.tried = 0;
    float o[ACTIONS];
    auto t0 = std::chrono::steady_clock::now();
    n.run(s, o);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    thoughts++; spent += ms; longest = std::max(longest, ms);
    int best = 0;
    for (int i = 1; i < ACTIONS; i++) if (o[i] > o[best]) best = i;
    double top = o[best], sum = 0, pr[ACTIONS];
    for (int i = 0; i < ACTIONS; i++) sum += pr[i] = (s.may >> i & 1) ? std::exp(o[i] - top) : 0;
    if (heat > 0) {
        double w[ACTIONS], all = 0;
        for (int i = 0; i < ACTIONS; i++) all += w[i] = (s.may >> i & 1) ? std::exp((o[i] - top) / heat) : 0;
        dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5;
        double x = dice / 4294967296.0 * all;
        for (int i = 0; i < ACTIONS; i++) if (w[i] > 0) { best = i; x -= w[i]; if (x < 0) break; }
    }
    int must = force ? force(p, s) : -1;
    if (must >= 0) best = must;
    if (best >= A_HERO && best < A_BUY) { q.heroOpen = true; q.heroUses++; q.heroState = print(*this, p, true); }
    q.last = best; q.steps++; if (best == A_REFRESH) q.refreshes++;
    if (onStep) onStep(p, s, best, (float)std::log(std::max(1e-12, pr[best] / sum)), must >= 0 ? 2 : 0);
    return best;
}
void Brain::told(int p, int a) {
    if (!onStep || p < 1 || p > 8 || a < 0 || a >= ACTIONS || nets.empty()) return;
    Seen s;
    pl[p].stuck = 0;
    see(p, s, nets[0].get());
    pl[p].steps++; if (a == A_REFRESH) pl[p].refreshes++;
    if (s.may >> a & 1) onStep(p, s, a, 0, 1);
}

// ---------------------------------------------------------------- the heroes' skills
// The network saw few heroes while it learned and aims every skill at the strongest card; the written rules for shopping use none.
// These rules know each skill: when it pays, on which card, and how to answer the question it asks. No dice: the same on every machine.
static const char *RULED[] = {"陆战队员", "飞龙", "探机", "拟态雏虫", "德拉肯钻机", "维京战机", "蒙斯克", "机械哨兵", "阿巴瑟", "执政官", "雷诺", "先知", "雷神", "爆虫",
    "凯瑞甘Z", "德哈卡", "飓风20230325", "虚空辉光舰", "科学球", "休伯利安点唱机", "亚顿之矛新", "飞蛇2", "埃蒙", "分裂池", "感染虫", "解放者防卫模式", "解放者战机模式",
    "医疗兵", "斯旺", "矿骡", "狂热者", "火蝠"};
static const char *SHARED[] = {"矿骡", "虚空辉光舰", "飞蛇2", "先知", "维京战机", "蒙斯克"};      // the network already does well with these: the rules take them only where it does not play
int Brain::option(int p, const char *key, int def) {
    auto o = h.options.find("ai." + std::to_string(p) + "." + key);
    if (o == h.options.end()) o = h.options.find(std::string("ai.") + key);
    return o == h.options.end() ? def : atoi(o->second.c_str());
}
bool Brain::heroRules(int p) {
    if (p < 0 || p > 15) return false;
    if (!rulesOn[p]) rulesOn[p] = option(p, "hero", 1) ? 2 : 1;
    return rulesOn[p] == 2;
}
bool Brain::netPlays(int p) { int n = option(p, "net", 1); return n >= 1 && n <= (int)nets.size() && nets[n - 1]; }
const std::string &Brain::heroName(int id) {
    static const std::string none, pre = "ge_角色id_";
    if (heroNames.empty()) for (auto &g : map.at) if (g.first.compare(0, pre.size(), pre) == 0) heroNames[h.vm.mem[g.second]] = g.first.substr(pre.size());
    auto i = heroNames.find(id);
    return i == heroNames.end() ? none : i->second;
}
bool Brain::ruled(int p, int id) {
    if (!heroRules(p)) return false;
    const std::string &n = heroName(id);
    bool in = false;
    for (auto r : RULED) in = in || n == r;
    if (!in) return false;
    for (auto s : SHARED) if (n == s) return !netPlays(p);
    return true;
}
void Brain::judge(int p, int effect) {
    Player &q = pl[p];
    if (!q.ruleOpen) return;
    q.ruleOpen = false;
    if (effect == 0) { q.ruleFailed[q.ruleHero] |= 1u << q.ruleAim; if (q.ruleAim) q.ruleNo[q.ruleHero] = q.ruleKey; }     // not on that card again in this round, nor later while it stays the same
    if (onHero) onHero(p, q.ruleRound, q.ruleHero, q.ruleAim, q.ruleWhen, effect, q.ruleMoney);
}
static int where(Brain &B, int p) {                                  // 0 no shopping now, 1 in the shop, 2 placing a card, 3 answering a question
    Map &M = B.map; auto m = [&](int a) { return B.h.vm.mem[a]; };
    if (m(M.phase) != 2) return 0;
    if (m(M.placing + p)) return 2;
    int d = m(M.shown + p), b = m(M.box + p);
    return d > 0 && d < (int)B.h.dialogs.size() && B.h.dialogs[d].alive && (B.h.dialogs[d].vis >> p & 1) && b > 0 && b <= 30 ? 3 : 1;
}
static uint64_t after(Brain &B, int p) {                             // the goods and every unit on the board: what a skill can change
    Map &M = B.map; auto &v = B.h.vm.mem;
    uint64_t x = print(B, p, true);
    for (int i = 1; i <= 7; i++) { int c = M.cardOf(p, i), n = std::max(0, std::min(200, v[c + M.cUnits])); for (int u = 1; u <= n; u++) x = (x ^ (uint32_t)v[c + M.cUnit + u]) * 1099511628211ull; }
    return x;
}
static void fresh(Brain &B, int p) {                                 // a new round: every skill may be tried again
    Player &q = B.pl[p];
    int round = B.h.vm.mem[B.map.round];
    if (q.ruleRound == round) return;
    B.judge(p, 2);
    q.ruleRound = round; q.ruleFirst = true; q.picks = 0;
    for (int k = 0; k < 3; k++) q.ruleUses[k] = 0, q.ruleFailed[k] = 0;
}
static bool attribute(Brain &B, int32_t unit, const char *what) {    // UnitTypeTestAttribute of the map
    auto f = B.h.vm.funcId.find("UnitTypeTestAttribute");
    if (unit <= 0 || f == B.h.vm.funcId.end() || !B.h.vm.bound[f->second]) return false;
    gx::Thread t; int32_t a[2] = {unit, B.h.C(what)};
    return B.h.vm.bound[f->second](B.h.vm, t, a) != 0;
}

namespace {
struct Card { int i = 0, c = 0, t = 0, star = 0, race = -1, gold = 0, units = 0, ident = 0, ups = 0, copies = 0, primal = 0; double v = 0, w = 1; };
struct Look {                                                        // one player's things, as the rules for heroes see them
    Brain &B; Map &M; int p;
    int money, gas, level, round, life, limit, cards = 0, stored = 0, offers = 0, empty = 0, races[12] = {}, kept[12] = {};
    Card c[8];
    uint32_t failed = 0;                                             // cards the skill was tried on in this round without effect
    int m(int a) const { return B.h.vm.mem[a]; }
    double weight(int32_t text) const { auto i = B.h.weights.find(B.h.vm.cstr(text)); return i == B.h.weights.end() ? 1.0 : i->second / 1000.0; }
    Look(Brain &b, int player) : B(b), M(b.map), p(player) {
        money = m(M.money + p); gas = m(M.gas + p); level = m(M.level + p); round = m(M.round); life = m(M.life + p); limit = m(M.limit + p);
        for (int i = 1; i <= 8; i++) if (m(M.offer(p, i))) offers++;
        for (int i = 9; i <= 14; i++) { int t = m(M.offer(p, i)); if (t > 0 && t <= 200) { stored++; int r = m(M.templ(t) + M.cRace); if (r >= 0 && r < 12) kept[r]++; } }
        for (int i = 1; i <= 7; i++) {
            Card &x = c[i];
            x.i = i; x.c = M.cardOf(p, i); x.t = m(x.c + M.cIndex);
            if (!x.t) { empty++; continue; }
            cards++;
            x.star = m(x.c + M.cStar); x.race = m(x.c + M.cRace); x.gold = m(x.c + M.cGold) != 0; x.units = std::max(0, std::min(200, m(x.c + M.cUnits))); x.ident = m(x.c + M.cIdent);
            x.ups = m(x.c + M.cEffects); x.primal = M.cIdent2 >= 0 && m(x.c + M.cIdent2) == 2;
            x.w = x.t > 0 ? weight(m(x.c + M.cName)) : 1.0;
            x.v = (M.worth(x.c) + m(M.extra + p * 8 + i) / 4096.0 + x.star * 60 + x.ups * 120) * x.w;
            if (x.race >= 0 && x.race < 12) races[x.race]++;
        }
        for (int i = 1; i <= 7; i++) if (c[i].t > 0) {               // copies that make a triple with this card: on the board (not golden) and stored
            for (int j = 1; j <= 7; j++) if (j != i && c[j].t == c[i].t && !c[j].gold) c[i].copies++;
            for (int j = 9; j <= 14; j++) if (m(M.offer(p, j)) == c[i].t) c[i].copies++;
        }
    }
    template <class F, class K> int top(F ok, K key) const {         // the card with the highest key among those ok, -1 when none
        int s = -1; double hi = 0;
        for (int i = 1; i <= 7; i++) if (c[i].t && !(failed >> i & 1) && ok(c[i])) { double k = key(c[i]); if (s < 0 || k > hi) { s = i; hi = k; } }
        return s;
    }
    template <class F> int best(F ok) const { return top(ok, [](const Card &x) { return x.v; }); }
    template <class F> int worst(F ok) const { return top(ok, [](const Card &x) { return -x.v; }); }
    template <class F> int count(int i, F ok) const {                // units of a card, not illusions, that are ok
        int n = 0;
        for (int u = 1; u <= c[i].units; u++) if (!m(c[i].c + M.cGhost + u) && ok(m(c[i].c + M.cUnit + u))) n++;
        return n;
    }
};
int adunBest(const Look &L) {                                        // Spear of Adun: the place (1-5) of the best thing the shards buy now, 0 none
    Map &M = L.M; int p = L.p;
    int shards = M.opt("gv_亚顿之矛太阳能碎片数量"), list = M.opt("gv_亚顿之矛兑换内容索引"), all = M.opt("gv_亚顿之矛已设计兑换内容");
    if (shards < 0 || list < 0 || all < 0 || M.adunSize <= 0 || M.adunKind < 0 || M.adunValue < 0 || M.adunCost < 0) return 0;
    int s = 0; double hi = 0;
    for (int pos = 1; pos <= 5; pos++) {
        int x = L.m(list + p * 6 + pos); if (x <= 0 || x > 50) continue;
        int e = all + x * M.adunSize, kind = L.m(e + M.adunKind), v = L.m(e + M.adunValue), cost = L.m(e + M.adunCost);
        if (cost > L.m(shards + p)) continue;
        double worth = 0;
        if (kind == 1 && L.cards >= 4) worth = 100 + L.cards;                                         // an upgrade for every card on the board
        if (kind == 0 && v > 0 && v <= 200 && L.stored < 6) { int star = L.m(M.templ(v) + M.cStar); if (star >= std::max(3, L.level)) worth = star; }   // a card as good as the tavern sells
        if (worth > hi) { hi = worth; s = pos; }
    }
    return s;
}
}

// When a hero's skill pays: -1 not now, 0 now and no card needed, else now on that card.
static int rule(Brain &B, Look &L, int k, const std::string &n, int when, int card, bool first) {
    Map &M = B.map; int p = L.p; const Card *c = L.c;
    auto m = [&](int a) { return B.h.vm.mem[a]; };
    auto any = [](const Card &x) { return x.t > 0; };
    auto plain = [](const Card &x) { return x.t > 0 && !x.gold && !x.copies && x.ident != 2 && x.ident != 6 && x.ident != 9; };     // an ordinary card without a pair
    auto triple = [](const Card &x) { return x.t > 0 && !x.gold && x.ident != 5 && x.ident != 7; };                                   // a card that can be tripled
    // minerals left at the end of a turn are lost: these skills turn them into something
    if (n == "陆战队员") return when == 1 && L.money >= 2 && L.stored < 6 ? 0 : -1;                                     // a card a star lower than the tavern's, to discover for 2
    if (n == "飞龙") return when == 0 && L.money >= 2 && L.stored < 6 ? 0 : -1;                                         // a card of the swarm up to the tavern's star, one of four, for 2: better than buying
    if (n == "探机") { if (when != 1 || L.money < 1 || !L.cards) return -1; int s = L.best([](const Card &x) { return x.t > 0 && x.race == 2; }); return s > 0 ? s : L.best(any); }  // pylons for 1
    if (n == "拟态雏虫") return when == 1 && L.money >= 1 && L.cards ? L.best(any) : -1;                                  // a bet on losing the fight: paid back twice, with units
    if (n == "维京战机") { int a = M.opt("gv_玩家的瓦斯上限"); return when == 1 && L.money >= 4 && a >= 0 && L.gas + 2 <= m(a + p) ? 0 : -1; }  // 4 minerals into 2 gas
    if (n == "蒙斯克") {                                                                                                   // royal guards, for a price that grows
        int a = M.opt("gv_蒙斯克技能费用");
        if (when != 1 || a < 0 || L.money < m(a + p * 5 + k)) return -1;
        static const char *guard[] = {"Battlecruiser2", "ThorAP2", "SiegeTank", "VikingFighter", "VikingAssault", "GhostLaserLines", "Marauder", "SiegeBreaker", "HelsAngelFighter", "HelsAngelAssault", "DominionKillTeam", "MengskMarauder"};
        std::set<int32_t> ids; for (auto g : guard) ids.insert(B.h.vm.str(g));
        for (int i = 1; i <= 7; i++) if (c[i].t > 0 && L.count(i, [&](int32_t u) { return ids.count(u) > 0; })) return 0;
        return -1;
    }
    if (n == "机械哨兵") {                                                                                                 // a copy for 3: the third of a triple, or a pair with what is left at the end of a turn
        if (L.money < 3 || L.stored >= 6) return -1;
        int s = L.best([&](const Card &x) { return triple(x) && x.star < 5 && x.copies == 1; });
        if (s > 0) return s;
        return when == 1 && L.round >= 3 ? L.best([&](const Card &x) { return triple(x) && x.star < 5 && x.copies == 0; }) : -1;
    }
    if (n == "阿巴瑟") {                                                                                                   // the weakest card into one of a star more
        if (when != 1 || L.money < 2 || L.cards < 3 || L.round < 3) return -1;
        double all = 0; for (int i = 1; i <= 7; i++) all += c[i].t > 0 ? c[i].v : 0;
        int s = L.worst([&](const Card &x) { return plain(x) && x.star >= 1 && x.star <= 5; });
        return s > 0 && c[s].v <= all / L.cards * 0.8 ? s : -1;
    }
    if (n == "执政官") {                                                                                                   // a card and its right neighbour, of two races, into one golden card
        if (when != 0 || L.cards < 3 || L.round < 3) return -1;
        int s = -1; double hi = 0;
        for (int i = 1; i < 7; i++) if (!(L.failed >> i & 1) && plain(c[i]) && plain(c[i + 1]) && c[i].race != c[i + 1].race && c[i].v + c[i + 1].v > hi) { hi = c[i].v + c[i + 1].v; s = i; }
        return s;
    }
    if (n == "雷诺") return when == 0 && (L.round >= 6 || L.level >= 4) ? L.best([](const Card &x) { return x.t > 0 && !x.gold && x.star < 6; }) : -1;     // once: the best card golden
    if (n == "先知") return when == 0 && L.round >= 5 ? L.best([&](const Card &x) { return x.t > 0 && x.ups < L.limit; }) : -1;                               // once: an upgrade of choice
    if (n == "雷神") return when == 0 && L.round >= 3 ? L.top([](const Card &x) { return x.t > 0 && x.star >= 1 && x.star <= 5 && x.w < 0.97; }, [](const Card &x) { return -x.w; }) : -1;  // a poor card's text for a better one
    if (n == "爆虫") {                                                                                                     // half again the units of a card: once before tavern 4, once late
        bool now = L.level <= 3 ? L.round >= 3 : L.level >= 5 || L.round >= 10;
        return when == 0 && now ? L.best([](const Card &x) { return x.t > 0 && x.units >= 3; }) : -1;
    }
    if (n == "凯瑞甘Z") return when == 0 && L.gas >= 6 && L.cards >= 6 && (L.level >= 5 || L.round >= 10) ? 0 : -1;    // once, on the final board: the first units twice
    if (n == "德哈卡") {                                                                                                   // essence: evolve primal units, or turn a weak card primal
        int a = M.opt("gv_德哈卡精华计数");
        if (when != 0 || a < 0) return -1;
        bool primal = false; for (int i = 1; i <= 7; i++) primal = primal || (c[i].t > 0 && c[i].primal);
        if (m(a + p) >= 1 && primal) { int s = L.top([](const Card &x) { return x.t > 0 && x.primal; }, [](const Card &x) { return (double)x.units; }); if (s > 0) return s; }
        return m(a + p) >= 6 && !primal && L.cards >= 3 && L.round >= 4 ? L.worst(plain) : -1;
    }
    if (n == "飓风20230325") {                                                                                             // 1 mineral: a race nobody here plays leaves the shop
        int a = M.opt("gv_商店允许出售某个种族的卡牌");
        if (when != 0 || a < 0 || L.round < 3 || L.money < 1 || L.cards < 3) return -1;
        for (int r = 0; r < 4; r++) if (m(a + p * 4 + r) && !L.races[r] && !L.kept[r]) return 0;
        return -1;
    }
    if (n == "虚空辉光舰") { int a = M.opt("gv_虚空辉光舰玩家激活的形态"); return when == 0 && a >= 0 && m(a + p) == 0 ? 0 : -1; }   // a form whenever none is on
    if (n == "科学球") { int a = M.opt("gv_科学球已记录单位数量"); return when == 0 && a >= 0 && L.empty && L.round >= 5 && (m(a + p) >= 12 || (L.round >= 10 && m(a + p) >= 6)) ? 0 : -1; }  // the sample card, once it holds enough
    if (n == "休伯利安点唱机") return when == 0 && L.stored < 6 && (L.level >= 5 || L.round >= 10) ? 0 : -1;             // once: any card of the highest star
    if (n == "亚顿之矛新") return when == 0 && adunBest(L) > 0 ? 0 : -1;                                                  // shards: an upgrade for all, or a good card
    if (n == "飞蛇2") {                                                                                                    // once: the opponent's best card
        if (when != 0 || L.stored >= 6) return -1;
        int foe = 0, top = 0;
        for (int i = 1; i <= 8; i++) if (m(M.queue + i) == p) foe = m(M.queue + (i & 1 ? i + 1 : i - 1));
        if (foe < 1 || foe > 8 || m(M.life + foe) <= 0) return -1;
        for (int i = 1; i <= 7; i++) { int x = M.cardOf(foe, i); if (m(x + M.cIndex) > 0) top = std::max(top, m(x + M.cStar)); }
        return top >= 5 || (L.round >= 12 && top >= L.level) ? 0 : -1;
    }
    if (n == "埃蒙") {                                                                                                     // x cards of x stars into one of x + 1: only cheap ones
        if (when != 0 || L.round < 4) return -1;
        int count[8] = {};
        for (int i = 1; i <= 7; i++) if (c[i].t && c[i].star >= 1 && c[i].star <= 7) count[c[i].star]++;
        for (int x = 2; x <= 7; x++) if (count[x] >= x) {
            if (x > L.level - 1 || count[x] > x + 1) return -1;
            for (int i = 1; i <= 7; i++) if (c[i].t && c[i].star == x && (c[i].gold || c[i].copies)) return -1;
            return 0;
        }
        return -1;
    }
    if (n == "分裂池") {                                                                                                   // a card that hatches, hatching now
        if (when != 0 || M.cSpecial < 0) return -1;
        return L.best([&](const Card &x) { return x.t > 0 && ((x.i > 1 && c[x.i - 1].t) || (x.i < 7 && c[x.i + 1].t)) && B.h.vm.cstr(m(x.c + M.cSpecial)).find("Hatch") != std::string::npos; });
    }
    if (n == "感染虫") {                                                                                                   // a weak Terran card feeds the egg every round
        bool egg = false; for (int i = 1; i <= 7; i++) egg = egg || c[i].t == -1;
        return when == 0 && egg && L.round >= 4 ? L.worst([&](const Card &x) { return plain(x) && x.race == 0 && x.units >= 3; }) : -1;
    }
    // Liberator: the guard form buys at 2 but gets no new goods and no refresh, the fighter form refreshes and restocks but buys at 4.
    // A fresh shop is bought in guard form; the leftovers too, unless they are few or the minerals many; then fighter form again, so that the next round restocks
    if (n == "解放者防卫模式") return (first && (L.offers < 3 || L.money >= 8)) || when == 1 ? 0 : -1;
    if (n == "解放者战机模式") return first && L.money >= 4 && L.offers >= 3 && (L.cards < 7 || L.stored < 6) ? 0 : -1;
    if (n == "医疗兵") return when == 2 && card >= 1 && card <= 7 && c[card].t > 0 && c[card].units >= 2 && L.cards >= 3 ? card : -1;                              // the units of a card about to be sold go to the others
    if (n == "斯旺") {                                                                                                     // the machines of a card about to be sold become parts
        if (when != 2 || card < 1 || card > 7 || c[card].t <= 0) return -1;
        bool factory = false; for (int i = 1; i <= 7; i++) factory = factory || c[i].t == -2;
        return (factory || L.empty) && L.count(card, [&](int32_t u) { return attribute(B, u, "c_unitAttributeMechanical"); }) > 0 ? card : -1;
    }
    if (n == "矿骡") return 0;                                                                                             // a round's minerals now, 2 next round
    return -1;        // 狂热者 shows only text; 火蝠 (the board for five-star cards) lost places in tests even when used once, at tavern 4 or lower;
                      // 德拉肯钻机: the minerals it should pay back never showed up at the start of a round (they are set to the cap), so what goes in is lost
}

int Brain::hero(int p, int when, int card) {
    Map &M = map;
    if (!M.good || p < 1 || p > 8 || !heroRules(p)) return 0;
    auto m = [&](int a) { return h.vm.mem[a]; };
    Player &q = pl[p];
    fresh(*this, p);
    if (where(*this, p) != 1) return 0;
    if (q.ruleOpen) judge(p, after(*this, p) != q.ruleState);                    // back in the shop: did it do anything?
    bool first = q.ruleFirst;
    q.ruleFirst = false;
    if (m(M.heroOff)) return 0;
    Look L(*this, p);
    for (int k = 1; k <= std::min(2, m(M.number + p)); k++) {
        int x = m(M.hero + p * 5 + k);
        if (x <= 0 || x > 90 || m(M.banned + p * 5 + k) || q.ruleUses[k] >= 6) continue;
        int id = m(M.heroes + x * M.heroSize + M.hId);
        if (!ruled(p, id)) continue;
        L.failed = q.ruleFailed[k];
        int aim = rule(*this, L, k, heroName(id), when, card, first);
        if (aim < 0 || aim > 7 || (q.ruleFailed[k] >> aim & 1)) continue;
        uint64_t key = 0;
        if (aim) { const Card &c = L.c[aim]; for (int v : {id, aim, c.t, c.units, c.ups, c.gold, L.level}) key = (key ^ (uint32_t)v) * 1099511628211ull; }
        if (aim && key == q.ruleNo[k]) continue;
        q.ruleOpen = true; q.ruleHero = k; q.ruleAim = aim; q.ruleWhen = when; q.ruleMoney = L.money; q.ruleKey = key; q.ruleUses[k]++; q.ruleState = after(*this, p);
        q.last = -1;                                                             // the network's last choice did not fail: this came between
        return k + 8 * aim;
    }
    return 0;
}

int Brain::pick(int p) {
    Map &M = map;
    if (!M.good || p < 1 || p > 8 || !heroRules(p)) return 0;
    auto m = [&](int a) { return h.vm.mem[a]; };
    Player &q = pl[p];
    fresh(*this, p);
    if (!q.ruleOpen || where(*this, p) != 3 || q.picks >= 30) return 0;        // only questions the rules' own use asked
    int b = m(M.box + p), x = M.boxes + (p * 31 + b) * M.boxSize, n = std::min(7, m(x + M.bCount)), below = m(x + M.bBelow), trig = M.bTrig >= 0 ? m(x + M.bTrig) : 0;
    auto is = [&](const char *g) { int a = M.opt(g); return a >= 0 && m(a) != 0 && (m(a) == below || m(a) == trig); };
    auto o = [&](int i) { return x + M.bOptions + i * M.optSize; };
    auto value = [&](int i) { return m(o(i) + M.oValue); };
    auto kind = [&](int i) { return m(o(i) + M.oKind); };
    auto choose = [&](auto key) { int s = 0; double hi = -1e8; for (int i = 1; i <= n; i++) if (m(o(i) + M.oMouse)) { double v = key(i); if (v > hi) { hi = v; s = i; } } return s; };    // -1e8 and less: never
    auto want = [&](int v) { return choose([&](int i) { return value(i) == v ? 1.0 : -1e9; }); };
    Look L(*this, p);
    int r = 0;
    if (is("gt_飓风放弃响应触发器")) r = choose([&](int i) { int v = value(i); return v >= 0 && v < 4 && !L.races[v] && !L.kept[v] ? -(double)v : -1e9; });   // the race to take out of the shop
    else if (is("gt_维京战机取消响应触发器")) r = L.money >= 4 ? want(2) : 0;                                                  // 2: minerals into gas
    else if (is("gt_拟态虫放弃响应触发器")) r = L.money >= 1 ? want(std::min(2, L.money)) : 0;                                 // what is left, up to 2
    else if (is("gt_虚空辉光舰取消")) r = want(L.life <= 30 ? 1 : 3);                                                          // less damage when life is low, else an upgrade every round
    else if (is("gt_亚顿之矛取消兑换内容")) { int pos = adunBest(L); r = pos ? want(pos) : 0; }
    else if (is("gt_休伯利安点唱机放弃选择触发器")) {
        int cards = 0;
        for (int i = 1; i <= n; i++) if ((kind(i) == 1 || kind(i) == 2) && value(i) > 0 && value(i) <= 200) cards++;
        if (is("gt_休伯利安点唱机选择星级选择触发器")) r = choose([&](int i) { return (double)value(i); });                     // the highest star
        else if (cards) r = choose([&](int i) {                                                                              // the card worth most
            int v = value(i);
            if (!(kind(i) == 1 || kind(i) == 2) || v <= 0 || v > 200) return -1e9;
            int t = M.templ(v), race = m(t + M.cRace);
            return L.weight(m(t + M.cName)) * (M.worth(t) + m(t + M.cStar) * 60.0) * (1 + 0.1 * (race >= 0 && race < 12 ? L.races[race] : 0));
        });
        else r = choose([&](int i) { int v = value(i); return v >= 0 && v < 12 ? L.races[v] * 10.0 + L.kept[v] * 3.0 - v * 0.01 : -1e9; });    // the race played most
    } else if (is("gt_雷神技能放弃")) {                                                    // a better text than the card has, else nothing
        double now = q.ruleAim >= 1 && q.ruleAim <= 7 ? L.c[q.ruleAim].w : 1.0;
        r = choose([&](int i) { int v = value(i); return (kind(i) == 1 || kind(i) == 2) && v > 0 && v <= 200 ? L.weight(m(M.templ(v) + M.cName)) : -1e9; });
        if (r && L.weight(m(M.templ(value(r)) + M.cName)) < now + 0.03) r = 0;
    } else if (is("gt_先知放弃技能")) {                                                    // the upgrade that did best in practice
        bool shiny = q.ruleAim >= 1 && q.ruleAim <= 7 && L.c[q.ruleAim].gold;
        r = choose([&](int i) {
            int v = value(i);
            if (kind(i) != 3 || v <= 0 || v > 100) return -1e9;
            int32_t name = m(M.ups + v * M.upSize + M.uName);
            return shiny && h.vm.cstr(name) == "金光闪闪" ? -1e9 : L.weight(name);
        });
    } else return 0;                                                                // not a question of these rules
    if (!r) { r = -1; q.ruleFailed[q.ruleHero] = ~0u; }                             // nothing worth taking: give it up, and not again in this round
    q.picks++;
    return r;
}

std::shared_ptr<Brain> attach(Host &h) {
    auto b = std::make_shared<Brain>(h);
    if (!b->map.good) { for (auto &l : h.log) if (l.compare(0, 6, "brain:") == 0) fprintf(stderr, "%s\n", l.c_str()); }
    auto *q = b.get();
    h.vm.bind("NetThink", [b, q](gx::VM &v, gx::Thread &, const int32_t *a) -> int32_t { return q->map.good ? q->think(a[0], a[1], a[2] / 100.0) + 1 : 0; });       // 0: nobody here, else 1 + action
    h.vm.bind("NetTold", [q](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { if (q->map.good) q->told(a[0], a[1]); return 0; });
    h.vm.bind("NetHero", [q](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return q->hero(a[0], a[1], a[2]); });
    h.vm.bind("NetPick", [q](gx::VM &, gx::Thread &, const int32_t *a) -> int32_t { return q->pick(a[0]); });
    h.vm.rejoin();
    return b;
}

}
