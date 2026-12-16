#include "galaxy.h"
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <unordered_set>

namespace gx {

enum Op : int32_t {
    O_PUSH, O_LDG, O_STG, O_LDL, O_STL, O_LEAG, O_LEAL, O_IDX, O_OFF, O_LDI, O_STI, O_DUP, O_POP, O_ZERO,
    O_ADD, O_SUB, O_MUL, O_DIV, O_MOD, O_FMUL, O_FDIV, O_AND, O_OR, O_XOR, O_SHL, O_SHR, O_NEG, O_NOT, O_LNOT,
    O_EQ, O_NE, O_LT, O_LE, O_GT, O_GE, O_CAT, O_I2F, O_F2I, O_I2F1,
    O_JMP, O_JZ, O_JNZ, O_JZK, O_JNZK, O_CALL, O_CALLI, O_NATIVE, O_RET, O_RETV
};
static const int32_t LOCAL = 0x40000000;

VM::VM() { pool.push_back(""); pool.push_back(""); poolId[""] = 0; }          // an empty text and null are the same to scripts: the map tests the same words for either

int32_t VM::str(const std::string &s) {
    auto it = poolId.find(s);
    if (it != poolId.end()) return it->second;
    int32_t id = (int32_t)pool.size();
    pool.push_back(s);
    poolId.emplace(s, id);
    return id;
}

// ---------------------------------------------------------------- lexer
enum Tk : uint8_t { K_END, K_ID, K_INT, K_FIX, K_STR, K_OP };
struct Tok { Tk k; int line; int32_t v; std::string s; };

static std::vector<Tok> lex(const std::string &src) {
    std::vector<Tok> out;
    size_t i = 0, n = src.size();
    int line = 1;
    if (n >= 3 && (uint8_t)src[0] == 0xEF) i = 3;
    static const char *ops3[] = {"<<=", ">>="};
    static const char *ops2[] = {"==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", "->"};
    while (i < n) {
        char c = src[i];
        if (c == '\n') { line++; i++; continue; }
        if ((uint8_t)c <= ' ') { i++; continue; }
        if (c == '/' && i + 1 < n && src[i + 1] == '/') { while (i < n && src[i] != '\n') i++; continue; }
        if (isalpha((uint8_t)c) || c == '_') {
            size_t b = i;
            while (i < n && (isalnum((uint8_t)src[i]) || src[i] == '_')) i++;
            out.push_back({K_ID, line, 0, src.substr(b, i - b)});
            continue;
        }
        if (isdigit((uint8_t)c) || (c == '.' && i + 1 < n && isdigit((uint8_t)src[i + 1]))) {
            size_t b = i;
            if (c == '0' && i + 1 < n && (src[i + 1] | 32) == 'x') {
                i += 2;
                uint32_t v = 0;
                while (i < n && isxdigit((uint8_t)src[i])) v = v * 16 + (uint32_t)strtol(std::string(1, src[i++]).c_str(), nullptr, 16);
                out.push_back({K_INT, line, (int32_t)v, ""});
                continue;
            }
            bool dot = false;
            while (i < n && (isdigit((uint8_t)src[i]) || (src[i] == '.' && !dot))) dot |= src[i++] == '.';
            std::string t = src.substr(b, i - b);
            if (dot) out.push_back({K_FIX, line, fx(atof(t.c_str())), ""});
            else out.push_back({K_INT, line, (int32_t)strtoul(t.c_str(), nullptr, 10), ""});
            continue;
        }
        if (c == '"' || c == '\'') {
            std::string t;
            for (i++; i < n && src[i] != c; ) {
                if (src[i] != '\\') { if (src[i] == '\n') line++; t += src[i++]; continue; }
                char e = src[++i];
                i++;
                if (e == 'n') t += '\n';
                else if (e == 't') t += '\t';
                else if (e == 'r') t += '\r';
                else if (e == 'x') {
                    int v = 0;
                    for (int k = 0; k < 2 && isxdigit((uint8_t)src[i]); k++) v = v * 16 + (int)strtol(std::string(1, src[i++]).c_str(), nullptr, 16);
                    t += (char)v;
                } else if (e >= '0' && e <= '7') {
                    int v = e - '0';
                    for (int k = 0; k < (e == '0' ? 3 : 2) && src[i] >= '0' && src[i] <= '7'; k++) v = v * 8 + (src[i++] - '0');
                    t += (char)v;
                } else t += e;
            }
            i++;
            if (c == '\'') out.push_back({K_INT, line, t.empty() ? 0 : (uint8_t)t[0], ""});
            else out.push_back({K_STR, line, 0, t});
            continue;
        }
        std::string op;
        for (auto o : ops3) if (!src.compare(i, 3, o)) op = o;
        if (op.empty()) for (auto o : ops2) if (!src.compare(i, 2, o)) op = o;
        if (op.empty()) op = std::string(1, c);
        i += op.size();
        out.push_back({K_OP, line, 0, op});
    }
    out.push_back({K_END, line, 0, ""});
    return out;
}

// ---------------------------------------------------------------- compiler
struct Node;
using P = std::unique_ptr<Node>;
enum NK : uint8_t { N_NUM, N_STR, N_VAR, N_FN, N_IDX, N_FLD, N_UN, N_BIN, N_AND, N_OR, N_CALL };
struct Node { NK k; int line, type = 0; int32_t v = 0; std::string s; P a, b; std::vector<P> args; bool konst = false; };

struct Compiler {
    VM &vm;
    std::vector<Tok> t;
    size_t p = 0;
    int file = 0;
    struct Var { int type; int addr; bool local; bool konst; int32_t val; };
    std::map<std::string, int> slotId;
    void noteSlots(int ty) {                                 // remember what each slot is declared as, for Host::collect
        const Type t = vm.types[ty];
        if (t.k == T_ARRAY) { for (int i = 0; i < t.n; i++) noteSlots(t.sub); return; }
        if (t.k == T_STRUCT) { for (auto &f : vm.structs[t.sub].f) noteSlots(f.type); return; }
        std::string n = t.k == T_INT ? "int" : t.k == T_HANDLE ? t.name : "";
        auto i = slotId.find(n);
        if (i == slotId.end()) { i = slotId.emplace(n, (int)vm.slotName.size()).first; vm.slotName.push_back(n); }
        vm.slot.push_back((uint16_t)i->second);
    }
    std::unordered_map<std::string, Var> globals;
    std::vector<std::unordered_map<std::string, Var>> scopes;
    std::unordered_map<std::string, int> typeId, structId;
    std::unordered_set<std::string> included;
    std::vector<std::pair<int, std::vector<int>>> initCode;       // global initialisers, in order
    std::vector<int32_t> initBuf, initLine;
    int curFn = -1, frame = 0;
    std::vector<std::vector<int>> brk, cont;
    enum { VOID, INT, BOOL, FIXED, STRING, TEXT, NUL };

    explicit Compiler(VM &v) : vm(v) {
        static const std::pair<const char *, Kind> base[] = {{"void", T_VOID}, {"int", T_INT}, {"bool", T_BOOL}, {"fixed", T_FIXED},
            {"string", T_STRING}, {"text", T_TEXT}, {"null", T_NULL}, {"byte", T_INT}, {"char", T_INT}};
        for (auto &b : base) { Type x; x.k = b.second; x.name = b.first; typeId[b.first] = (int)vm.types.size(); vm.types.push_back(x); }
        static const char *handles[] = {"abilcmd", "actor", "actorscope", "aifilter", "bank", "bitmask", "camerainfo", "color", "doodad",
            "handle", "generichandle", "effecthistory", "marker", "order", "playergroup", "point", "region", "revealer", "sound",
            "soundlink", "timer", "transmissionsource", "trigger", "unit", "unitfilter", "unitgroup", "unitref", "wave", "waveinfo",
            "wavetarget", "datetime", "layoutframerel", "gamelink", "difficulty", "catalogentry", "scope", "model", "reply",
            "conversation", "objective", "ping", "portrait", "dialog", "control", "leaderboard", "board"};
        for (auto h : handles) { Type x; x.k = T_HANDLE; x.name = h; typeId[h] = (int)vm.types.size(); vm.types.push_back(x); }
    }

    [[noreturn]] void fail(const std::string &m) {
        throw std::runtime_error(vm.files[file] + ":" + std::to_string(t[p].line) + ": " + m + " near '" + t[p].s + "'");
    }
    bool is(const char *s) const { return (t[p].k == K_OP || t[p].k == K_ID) && t[p].s == s; }
    bool eat(const char *s) { if (!is(s)) return false; p++; return true; }
    void need(const char *s) { if (!eat(s)) fail(std::string("expected '") + s + "'"); }
    std::string ident() { if (t[p].k != K_ID) fail("expected a name"); return t[p++].s; }

    // ---- types
    int addType(Type x) {
        for (size_t i = 0; i < vm.types.size(); i++)
            if (vm.types[i].k == x.k && vm.types[i].sub == x.sub && vm.types[i].n == x.n && vm.types[i].name == x.name) return (int)i;
        vm.types.push_back(x);
        return (int)vm.types.size() - 1;
    }
    bool isType() const {
        if (t[p].k != K_ID) return false;
        const std::string &s = t[p].s;
        return typeId.count(s) || s == "structref" || s == "arrayref" || s == "funcref";
    }
    int parseType() {
        std::string n = ident();
        int ty;
        if (n == "structref" || n == "arrayref" || n == "funcref") {
            need("<");
            Type r;
            if (n == "funcref") { r.k = T_FUNC; r.sub = vm.funcId.at(ident()); }
            else { r.k = T_REF; r.sub = parseType(); }
            need(">");
            ty = addType(r);
        } else {
            auto it = typeId.find(n);
            if (it == typeId.end()) fail("unknown type " + n);
            ty = it->second;
        }
        std::vector<int> dims;
        while (eat("[")) {
            if (is("]")) dims.push_back(0);
            else {
                P e = expr();
                if (!e->konst) fail("array size is not constant");
                dims.push_back(e->v);
            }
            need("]");
        }
        for (size_t i = dims.size(); i--;) {
            Type a;
            a.k = T_ARRAY; a.sub = ty; a.n = dims[i]; a.size = dims[i] * vm.types[ty].size;
            ty = addType(a);
        }
        return ty;
    }
    Kind kind(int ty) const { return vm.types[ty].k; }
    bool aggregate(int ty) const { return kind(ty) == T_ARRAY || kind(ty) == T_STRUCT; }

    // ---- expressions
    P mk(NK k, int type) { P n(new Node); n->k = k; n->line = t[p].line; n->type = type; return n; }
    const Var *find(const std::string &s) const {
        for (size_t i = scopes.size(); i--;) { auto it = scopes[i].find(s); if (it != scopes[i].end()) return &it->second; }
        auto it = globals.find(s);
        return it == globals.end() ? nullptr : &it->second;
    }
    P expr() { return orE(); }
    P orE() {
        P a = andE();
        while (is("||")) { p++; P n = mk(N_OR, BOOL); n->a = std::move(a); n->b = andE(); a = std::move(n); }
        return a;
    }
    P andE() {
        P a = bin(0);
        while (is("&&")) { p++; P n = mk(N_AND, BOOL); n->a = std::move(a); n->b = bin(0); a = std::move(n); }
        return a;
    }
    static int prec(const std::string &s) {
        static const std::unordered_map<std::string, int> m = {{"|", 1}, {"^", 2}, {"&", 3}, {"==", 4}, {"!=", 4}, {"<", 5}, {">", 5}, {"<=", 5},
            {">=", 5}, {"<<", 6}, {">>", 6}, {"+", 7}, {"-", 7}, {"*", 8}, {"/", 8}, {"%", 8}};
        auto it = m.find(s);
        return it == m.end() ? 0 : it->second;
    }
    P bin(int min) {
        P a = unary();
        while (t[p].k == K_OP) {
            int pr = prec(t[p].s);
            if (!pr || pr <= min) break;
            std::string op = t[p++].s;
            P b = bin(pr);
            P n = mk(N_BIN, INT);
            n->s = op;
            Kind x = kind(a->type), y = kind(b->type);
            if (pr == 4 || pr == 5) n->type = BOOL;
            else if (x == T_FIXED || y == T_FIXED) n->type = FIXED;
            else if (x == T_TEXT || y == T_TEXT) n->type = TEXT;
            else if (x == T_STRING || y == T_STRING) n->type = STRING;
            if (a->konst && b->konst && x != T_STRING && y != T_STRING && x != T_TEXT && y != T_TEXT) {
                bool f = x == T_FIXED || y == T_FIXED;
                int64_t l = f && x != T_FIXED ? (int64_t)a->v * 4096 : a->v, r = f && y != T_FIXED ? (int64_t)b->v * 4096 : b->v, v = 0;
                bool ok = true;
                if (op == "+") v = l + r; else if (op == "-") v = l - r;
                else if (op == "*") v = f ? l * r / 4096 : l * r;
                else if (op == "/") { if (r) v = f ? l * 4096 / r : l / r; else ok = false; }
                else if (op == "%") { if (r) v = l % r; else ok = false; }
                else if (op == "<<") v = (int32_t)((uint32_t)l << (r & 31)); else if (op == ">>") v = (int32_t)l >> (r & 31);
                else if (op == "|") v = l | r; else if (op == "&") v = l & r; else if (op == "^") v = l ^ r;
                else if (op == "==") v = l == r; else if (op == "!=") v = l != r; else if (op == "<") v = l < r;
                else if (op == ">") v = l > r; else if (op == "<=") v = l <= r; else if (op == ">=") v = l >= r;
                if (ok) { n->k = N_NUM; n->v = (int32_t)v; n->konst = true; a = std::move(n); continue; }
            }
            n->a = std::move(a); n->b = std::move(b);
            a = std::move(n);
        }
        return a;
    }
    P unary() {
        if (t[p].k == K_OP && (is("-") || is("!") || is("~") || is("+"))) {
            std::string op = t[p++].s;
            P a = unary();
            if (op == "+") return a;
            if (a->konst && a->k == N_NUM) {
                a->v = op == "-" ? -a->v : op == "~" ? ~a->v : !a->v;
                if (op == "!") a->type = BOOL;
                return a;
            }
            P n = mk(N_UN, op == "!" ? (int)BOOL : a->type);
            n->s = op; n->a = std::move(a);
            return n;
        }
        return postfix();
    }
    P postfix() {
        P a = primary();
        for (;;) {
            if (eat("[")) {
                int ty = a->type;
                if (kind(ty) == T_REF) ty = vm.types[ty].sub;
                if (kind(ty) != T_ARRAY) fail("not an array");
                P n = mk(N_IDX, vm.types[ty].sub);
                n->v = ty;
                n->a = std::move(a); n->b = expr();
                need("]");
                a = std::move(n);
            } else if (is(".") || is("->")) {
                p++;
                std::string f = ident();
                int ty = a->type;
                if (kind(ty) == T_REF) ty = vm.types[ty].sub;
                if (kind(ty) != T_STRUCT) fail("not a struct before ." + f);
                const Field *fd = nullptr;
                for (auto &x : vm.structs[vm.types[ty].sub].f) if (x.name == f) fd = &x;
                if (!fd) fail("no field " + f);
                P n = mk(N_FLD, fd->type);
                n->v = fd->off;
                n->a = std::move(a);
                a = std::move(n);
            } else if (is("(")) {
                p++;
                if (a->k != N_FN && kind(a->type) != T_FUNC) fail("not a function");
                int fn = a->k == N_FN ? a->v : vm.types[a->type].sub;
                P n = mk(N_CALL, vm.funcs[fn].ret);
                n->v = fn;
                if (a->k != N_FN) n->a = std::move(a);
                while (!is(")")) { n->args.push_back(expr()); if (!eat(",")) break; }
                need(")");
                if (vm.funcs[fn].implied && vm.funcs[fn].params.empty()) for (auto &x : n->args) vm.funcs[fn].params.push_back(x->type);
                if (n->args.size() != vm.funcs[fn].params.size()) fail("wrong argument count for " + vm.funcs[fn].name);
                a = std::move(n);
            } else return a;
        }
    }
    P primary() {
        Tok &k = t[p];
        if (k.k == K_INT || k.k == K_FIX) { P n = mk(N_NUM, k.k == K_INT ? (int)INT : (int)FIXED); n->v = k.v; n->konst = true; p++; return n; }
        if (k.k == K_STR) { P n = mk(N_STR, STRING); n->v = vm.str(k.s); p++; return n; }
        if (eat("(")) { P n = expr(); need(")"); return n; }
        if (k.k != K_ID) fail("unexpected token");
        if (k.s == "true" || k.s == "false") { P n = mk(N_NUM, BOOL); n->v = k.s == "true"; n->konst = true; p++; return n; }
        if (k.s == "null") { P n = mk(N_NUM, NUL); n->konst = true; p++; return n; }
        const Var *v = find(k.s);
        if (v) {
            if (v->konst) { P n = mk(N_NUM, v->type); n->v = v->val; n->konst = true; p++; return n; }
            P n = mk(N_VAR, v->type);
            n->v = v->addr; n->konst = false; n->s = v->local ? "l" : "g";
            p++;
            return n;
        }
        auto f = vm.funcId.find(k.s);
        if (f == vm.funcId.end() && t[p + 1].k == K_OP && t[p + 1].s == "(") {      // an engine function nobody declared
            Func x;
            x.name = k.s; x.ret = INT; x.native = x.implied = true;
            vm.funcs.push_back(x);
            f = vm.funcId.emplace(k.s, (int)vm.funcs.size() - 1).first;
        }
        if (f == vm.funcId.end()) fail("unknown name " + k.s);
        P n = mk(N_FN, INT);
        n->v = f->second;
        p++;
        return n;
    }

    // ---- code generation
    int emitLine = 0;
    void e(int32_t x) { vm.code.push_back(x); vm.lineOf.push_back(file << 20 | (emitLine & 0xFFFFF)); }
    void e(int32_t o, int32_t x) { e(o); e(x); }
    int jump(Op o) { e(o, 0); return (int)vm.code.size() - 1; }
    void land(int at) { vm.code[at] = (int32_t)vm.code.size(); }

    void conv(int from, int to) {
        if (kind(from) == T_INT && kind(to) == T_FIXED) e(O_I2F);
        else if (kind(from) == T_FIXED && kind(to) == T_INT) e(O_F2I);
    }
    void addr(Node &n) {                              // leaves an address on the stack
        if (n.k == N_VAR) {
            if (kind(n.type) == T_REF) e(n.s == "l" ? O_LDL : O_LDG, n.v);
            else e(n.s == "l" ? O_LEAL : O_LEAG, n.v);
        } else if (n.k == N_IDX) {
            base(*n.a);
            gen(*n.b);
            const Type &a = vm.types[n.v];
            e(O_IDX); e(a.n); e(vm.types[a.sub].size);
        } else if (n.k == N_FLD) {
            base(*n.a);
            if (n.v) e(O_OFF, n.v);
        } else throw std::runtime_error(vm.files[file] + ":" + std::to_string(n.line) + ": not assignable");
    }
    void base(Node &n) {                              // address of the object a reference or variable names
        if (kind(n.type) == T_REF) gen(n); else addr(n);
    }
    void gen(Node &n) {
        emitLine = n.line;
        switch (n.k) {
        case N_NUM: case N_STR: e(O_PUSH, n.v); break;
        case N_FN: e(O_PUSH, n.v); break;
        case N_VAR:
            if (aggregate(n.type)) addr(n); else e(n.s == "l" ? O_LDL : O_LDG, n.v);
            break;
        case N_IDX: case N_FLD:
            addr(n);
            if (!aggregate(n.type)) e(O_LDI);
            break;
        case N_UN:
            gen(*n.a);
            e(n.s == "-" ? O_NEG : n.s == "!" ? O_LNOT : O_NOT);
            break;
        case N_AND: case N_OR: {
            gen(*n.a);
            int j = jump(n.k == N_AND ? O_JZK : O_JNZK);
            gen(*n.b);
            e(O_LNOT); e(O_LNOT);
            land(j);
            break;
        }
        case N_BIN: {
            Kind x = kind(n.a->type), y = kind(n.b->type);
            bool f = x == T_FIXED || y == T_FIXED;
            gen(*n.a);
            if (f && x == T_INT) e(O_I2F);
            gen(*n.b);
            if (f && y == T_INT) e(O_I2F);
            binop(n.s, f, n.type == STRING || n.type == TEXT);
            break;
        }
        case N_CALL: {
            Func &f = vm.funcs[n.v];
            for (size_t i = 0; i < n.args.size(); i++) { gen(*n.args[i]); conv(n.args[i]->type, f.params[i]); }
            emitLine = n.line;
            if (n.a) { gen(*n.a); e(O_CALLI, (int)n.args.size()); }
            else e(f.native ? O_NATIVE : O_CALL, n.v);
            break;
        }
        }
    }
    void binop(const std::string &s, bool f, bool str) {
        static const std::unordered_map<std::string, Op> m = {{"+", O_ADD}, {"-", O_SUB}, {"*", O_MUL}, {"/", O_DIV}, {"%", O_MOD}, {"&", O_AND},
            {"|", O_OR}, {"^", O_XOR}, {"<<", O_SHL}, {">>", O_SHR}, {"==", O_EQ}, {"!=", O_NE}, {"<", O_LT}, {"<=", O_LE}, {">", O_GT}, {">=", O_GE}};
        if (str && s == "+") e(O_CAT);
        else if (f && s == "*") e(O_FMUL);
        else if (f && s == "/") e(O_FDIV);
        else e(m.at(s));
    }

    // ---- statements
    void assignOrCall() {
        P l = expr();
        emitLine = l->line;
        if (t[p].k == K_OP && t[p].s.back() == '=' && t[p].s != "==") {
            std::string op = t[p++].s;
            op.pop_back();
            P r = expr();
            bool simple = l->k == N_VAR && !aggregate(l->type);
            if (!simple) {
                if (aggregate(l->type)) fail("cannot assign a whole array or struct");
                addr(*l);
                if (!op.empty()) { e(O_DUP); e(O_LDI); }
            } else if (!op.empty()) e(l->s == "l" ? O_LDL : O_LDG, l->v);
            if (op.empty()) { gen(*r); conv(r->type, l->type); }
            else {
                Kind x = kind(l->type), y = kind(r->type);
                bool f = x == T_FIXED || y == T_FIXED;
                if (f && x == T_INT) e(O_I2F);
                gen(*r);
                if (f && y == T_INT) e(O_I2F);
                binop(op, f, x == T_STRING || x == T_TEXT);
                if (f && x == T_INT) e(O_F2I);
            }
            emitLine = l->line;
            if (simple) e(l->s == "l" ? O_STL : O_STG, l->v); else e(O_STI);
        } else {
            gen(*l);
            if (kind(l->type) != T_VOID) e(O_POP);
        }
    }
    void localDecl() {
        bool k = eat("const");
        int ty = parseType();
        std::string n = ident();
        Var v{ty, frame, true, false, 0};
        int size = vm.types[ty].size;
        frame += size;
        if (eat("=")) {
            P r = expr();
            emitLine = r->line;
            if (k && r->konst) { v.konst = true; v.val = kind(ty) == T_FIXED && kind(r->type) == T_INT ? r->v * 4096 : r->v; }
            gen(*r); conv(r->type, ty);
            e(O_STL, v.addr);
        } else { e(O_ZERO); e(v.addr); e(size); }
        need(";");
        scopes.back()[n] = v;
    }
    void stmt() {
        emitLine = t[p].line;
        if (eat("{")) { scopes.emplace_back(); while (!is("}")) { if (t[p].k == K_END) fail("unexpected end"); stmt(); } p++; scopes.pop_back(); return; }
        if (eat(";")) return;
        if (eat("if")) {
            need("(");
            P c = expr();
            need(")");
            gen(*c);
            int j = jump(O_JZ);
            stmt();
            if (eat("else")) { int x = jump(O_JMP); land(j); stmt(); land(x); } else land(j);
            return;
        }
        if (eat("while")) {
            need("(");
            int top = (int)vm.code.size();
            P c = expr();
            need(")");
            gen(*c);
            int j = jump(O_JZ);
            brk.emplace_back(); cont.emplace_back();
            stmt();
            for (int x : cont.back()) vm.code[x] = top;
            e(O_JMP, top);
            land(j);
            for (int x : brk.back()) land(x);
            brk.pop_back(); cont.pop_back();
            return;
        }
        if (eat("do")) {
            int top = (int)vm.code.size();
            brk.emplace_back(); cont.emplace_back();
            stmt();
            need("while"); need("(");
            for (int x : cont.back()) land(x);
            P c = expr();
            need(")"); need(";");
            gen(*c);
            e(O_JNZ, top);
            for (int x : brk.back()) land(x);
            brk.pop_back(); cont.pop_back();
            return;
        }
        if (eat("for")) {
            need("(");
            scopes.emplace_back();
            if (isType()) localDecl(); else { if (!is(";")) assignOrCall(); need(";"); }
            int top = (int)vm.code.size(), j = -1;
            if (!is(";")) { P c = expr(); gen(*c); j = jump(O_JZ); }
            need(";");
            size_t step = p;                         // compiled after the body
            int depth = 0;
            while (depth || !is(")")) { if (t[p].k == K_END) fail("unexpected end"); if (is("(")) depth++; else if (is(")")) depth--; p++; }
            p++;
            brk.emplace_back(); cont.emplace_back();
            stmt();
            for (int x : cont.back()) land(x);
            size_t after = p;
            p = step;
            if (!is(")")) assignOrCall();
            p = after;
            e(O_JMP, top);
            if (j >= 0) land(j);
            for (int x : brk.back()) land(x);
            brk.pop_back(); cont.pop_back();
            scopes.pop_back();
            return;
        }
        if (eat("break")) { need(";"); if (brk.empty()) fail("break outside a loop"); brk.back().push_back(jump(O_JMP)); return; }
        if (eat("continue")) { need(";"); if (cont.empty()) fail("continue outside a loop"); cont.back().push_back(jump(O_JMP)); return; }
        if (eat("return")) {
            if (eat(";")) { e(O_RET); return; }
            P r = expr();
            need(";");
            gen(*r); conv(r->type, vm.funcs[curFn].ret);
            e(O_RETV);
            return;
        }
        if (is("const") || isType()) { localDecl(); return; }
        assignOrCall();
        need(";");
    }

    // ---- top level
    void include(const std::string &name) {
        std::string key = name;
        for (auto &c : key) c = c == '\\' ? '/' : (char)tolower((uint8_t)c);
        if (key.size() > 7 && key.substr(key.size() - 7) == ".galaxy") key.resize(key.size() - 7);
        if (!included.insert(key).second) return;
        std::string src;
        if (!vm.loader(name, src)) fail("include not found: " + name);
        auto st = std::move(t);
        size_t sp = p;
        int sf = file;
        file = (int)vm.files.size();
        vm.files.push_back(name);
        t = lex(src);
        p = 0;
        top();
        t = std::move(st); p = sp; file = sf;
    }
    void top() {
        while (t[p].k != K_END) {
            if (eat("include")) { if (t[p].k != K_STR) fail("include needs a name"); std::string n = t[p++].s; include(n); continue; }
            if (eat(";")) continue;
            if (eat("typedef")) { int ty = parseType(); typeId[ident()] = ty; need(";"); continue; }
            if (eat("struct")) {
                std::string n = ident();
                Struct s;
                s.name = n;
                need("{");
                while (!eat("}")) {
                    int ty = parseType();
                    s.f.push_back({ident(), ty, s.size});
                    s.size += vm.types[ty].size;
                    need(";");
                }
                eat(";");
                Type x;
                x.k = T_STRUCT; x.sub = (int)vm.structs.size(); x.size = s.size; x.name = n;
                vm.structs.push_back(s);
                typeId[n] = addType(x);
                continue;
            }
            bool native = false, konst = false;
            for (;;) { if (eat("native")) native = true; else if (eat("static")) {} else if (eat("const")) konst = true; else break; }
            int ty = parseType();
            std::string n = ident();
            if (is("(")) function(ty, n, native); else global(ty, n, konst);
        }
    }
    bool patch = false;                                            // own additions may replace functions of the map
    void function(int ret, const std::string &n, bool native) {
        need("(");
        Func f;
        f.name = n; f.ret = ret; f.native = native;
        while (!is(")")) {
            int ty = parseType();
            f.params.push_back(ty);
            f.pnames.push_back(t[p].k == K_ID ? ident() : "");
            if (!eat(",")) break;
        }
        need(")");
        auto it = vm.funcId.find(n);
        int id;
        if (it == vm.funcId.end()) { id = (int)vm.funcs.size(); vm.funcId[n] = id; vm.funcs.push_back(f); }
        else {
            id = it->second;
            if (vm.funcs[id].native) native = true;
            vm.funcs[id].pnames = f.pnames;
        }
        if (eat(";")) return;
        if (vm.funcs[id].defined && !patch) fail("function defined twice: " + n);
        vm.funcs[id].defined = true;
        vm.funcs[id].native = false;
        curFn = id;
        frame = 0;
        scopes.assign(1, {});
        for (size_t i = 0; i < f.params.size(); i++) {
            int ty = f.params[i];
            if (aggregate(ty)) { Type r; r.k = T_REF; r.sub = ty; ty = addType(r); }      // arrays go by reference
            scopes[0][f.pnames[i]] = Var{ty, frame++, true, false, 0};
        }
        vm.funcs[id].argSlots = frame;
        vm.funcs[id].pc = (int)vm.code.size();
        stmt();
        e(O_RET);
        vm.funcs[id].frame = frame;
        scopes.clear();
    }
    void global(int ty, const std::string &n, bool konst) {
        auto old = globals.find(n);
        Var v{ty, (int)vm.mem.size(), false, false, 0};
        if (old != globals.end()) v = old->second; else { vm.mem.resize(vm.mem.size() + vm.types[ty].size); noteSlots(ty); }
        if (eat("=")) {
            P r = expr();
            if (r->konst) {
                v.val = kind(ty) == T_FIXED && kind(r->type) == T_INT ? r->v * 4096 : r->v;
                if (konst) v.konst = true;
                vm.mem[v.addr] = v.val;
            } else if (r->k == N_STR) {
                v.val = r->v;
                vm.mem[v.addr] = v.val;
            } else {                                              // run at start-up
                size_t a = vm.code.size();
                emitLine = r->line;
                gen(*r); conv(r->type, ty);
                e(O_STG, v.addr);
                initBuf.insert(initBuf.end(), vm.code.begin() + a, vm.code.end());
                initLine.insert(initLine.end(), vm.lineOf.begin() + a, vm.lineOf.end());
                vm.code.resize(a); vm.lineOf.resize(a);
            }
        }
        need(";");
        globals[n] = v;
    }
};

bool VM::compile(const std::string &entry) {
    Compiler c(*this);
    files.push_back("<start>");
    c.t = lex("");
    try {
        std::string pre;
        if (loader("prelude", pre)) c.include("prelude");
        c.include(entry);
        c.patch = true;
        if (loader("tavern_ai", pre)) c.include("tavern_ai");
        if (loader("net_fast", pre)) c.include("net_fast");                                         // training only: no fights, no drawing
        for (auto &g : c.globals) globalAt[g.first] = g.second.addr;
    } catch (const std::exception &x) {
        errors.push_back(x.what());
        return false;
    }
    Func f;
    f.name = "<init>"; f.defined = true; f.pc = (int)code.size();
    code.insert(code.end(), c.initBuf.begin(), c.initBuf.end());
    lineOf.insert(lineOf.end(), c.initLine.begin(), c.initLine.end());
    code.push_back(O_RET); lineOf.push_back(0);
    initFunc = (int)funcs.size();
    funcs.push_back(f);
    bound.resize(funcs.size());
    calls.resize(funcs.size());
    for (auto &x : funcs)
        if (!x.native && !x.defined) errors.push_back("declared but never defined: " + x.name);
    for (auto &x : funcs)
        if (x.implied) errors.push_back("engine function without a declaration: " + x.name + " (" + std::to_string(x.params.size()) + " arguments)");
    return true;
}

void VM::bind(const std::string &n, Native f) {
    auto it = funcId.find(n);
    if (it == funcId.end()) return;
    if (funcs[it->second].native) bound[it->second] = std::move(f);
}

// ---------------------------------------------------------------- machine
Thread VM::start(int fn, const std::vector<int32_t> &args) {
    Thread t;
    const Func &f = funcs[fn];
    t.st = args;
    t.st.resize(f.argSlots);
    t.st.resize(f.frame);
    t.fn = fn; t.pc = f.pc; t.fp = 0;
    if (f.pc < 0) t.done = t.failed = true;
    return t;
}

std::string VM::where(const Thread &t) const {
    std::string s;
    auto one = [&](int fn, int pc) {
        int l = pc > 0 && pc <= (int)lineOf.size() ? lineOf[pc - 1] : 0;
        s += funcs[fn].name + " (" + files[l >> 20] + ":" + std::to_string(l & 0xFFFFF) + ")";
    };
    one(t.fn, t.pc);
    for (size_t i = t.fr.size(); i-- && t.fr.size() - i < 6;) { s += " <- "; one(t.fr[i].fn, t.fr[i].pc); }
    return s;
}

// Frequent neighbours become one instruction. The joined instruction only replaces the first word of the pair and steps over the
// second one, which stays where it is, so every jump target and every line number keeps its meaning.
enum Joined : int32_t {
    J_LDL_LDL = O_RETV + 1, J_LDL_PUSH, J_LDG_LDL, J_IDX_LDI, J_AT_L, J_AT_L_LDI, J_AT_K, J_PUSH_ADD, J_PUSH_SUB, J_OFF_LDI,
    J_EQ_JZ, J_NE_JZ, J_LT_JZ, J_LE_JZ, J_GT_JZ, J_GE_JZ, J_PUSH_EQ_JZ, J_PUSH_STL, J_LDL_IDX, J_END
};
static int width(int32_t o) {
    switch (o) {
    case O_IDX: case O_ZERO: return 3;
    case O_PUSH: case O_LDG: case O_STG: case O_LDL: case O_STL: case O_LEAG: case O_LEAL: case O_OFF: case O_JMP: case O_JZ: case O_JNZ: case O_JZK: case O_JNZK: case O_CALL: case O_CALLI: case O_NATIVE: return 2;
    default: return 1;
    }
}
void VM::join() {
    fast.resize(funcs.size());
    for (size_t i = 0; i < funcs.size(); i++) { const Func &f = funcs[i]; fast[i] = {f.pc, f.frame, f.argSlots, (int)f.params.size(), types[f.ret].k != T_VOID}; }
    if (plain.empty()) plain = code; else code = plain;
    const std::vector<int32_t> &was = plain;
    for (size_t i = 0; i < was.size(); i += width(was[i])) {
        int32_t o = was[i];
        if (o == O_CALL && funcs[was[i + 1]].defined && bound[was[i + 1]]) { code[i] = O_NATIVE; continue; }       // a script function with a proven built-in twin
        size_t j = i + width(o), k = j < was.size() ? j + width(was[j]) : j, l = k < was.size() ? k + width(was[k]) : k;
        int32_t p = j < was.size() ? was[j] : -1, q = k < was.size() ? was[k] : -1, r = l < was.size() ? was[l] : -1;
        if (o == O_LEAG && p == O_LDL && q == O_IDX) code[i] = r == O_LDI ? J_AT_L_LDI : J_AT_L;
        else if (o == O_LEAG && p == O_PUSH && q == O_IDX) code[i] = J_AT_K;
        else if (o == O_PUSH && p == O_EQ && q == O_JZ) code[i] = J_PUSH_EQ_JZ;
        else if (o == O_PUSH && p == O_ADD) code[i] = J_PUSH_ADD;
        else if (o == O_PUSH && p == O_SUB) code[i] = J_PUSH_SUB;
        else if (o == O_PUSH && p == O_STL) code[i] = J_PUSH_STL;
        else if (o == O_LDL && p == O_IDX) code[i] = J_LDL_IDX;
        else if (o == O_LDL && p == O_LDL) code[i] = J_LDL_LDL;
        else if (o == O_LDL && p == O_PUSH) code[i] = J_LDL_PUSH;
        else if (o == O_LDG && p == O_LDL) code[i] = J_LDG_LDL;
        else if (o == O_IDX && p == O_LDI) code[i] = J_IDX_LDI;
        else if (o == O_OFF && p == O_LDI) code[i] = J_OFF_LDI;
        else if (p == O_JZ && o >= O_EQ && o <= O_GE) code[i] = J_EQ_JZ + (o - O_EQ);
    }
}

#ifdef GX_PROF
volatile int gxFn = 0, gxNative = 0;
#define PROF(x) x
#else
#define PROF(x)
#endif
void VM::run(Thread &t, int64_t maxOps) {
    if (t.done) return;
    t.yield = false;
    if (fast.size() != funcs.size()) join();
    static const int ROOM = 512;                                   // more than any single expression needs; checked again at every call
    const int32_t *const c = code.data();
    int32_t *const g = mem.data();
    const int32_t gn = (int32_t)mem.size();
    size_t used = t.st.size();
    t.st.resize(used + ROOM * 2);
    int32_t *base = t.st.data(), *sp = base + used, *fp = base + t.fp, *end = base + t.st.size();
    const int32_t *pc = c + t.pc;
    int64_t left = maxOps;                                         // counted at jumps and calls only
    auto keep = [&] { t.pc = (int)(pc - c); t.fp = (int)(fp - base); t.st.resize(sp - base); t.ops += maxOps - left; };
    auto fail = [&](const std::string &m) { keep(); t.done = t.failed = true; if (onError) onError(t, m + " in " + where(t)); };
    auto at = [&](int32_t a) -> int32_t * {
        if (a >= LOCAL) { a -= LOCAL; return a < sp - base ? base + a : nullptr; }
        return a >= 0 && a < gn ? g + a : nullptr;
    };
    static const void *const go[J_END] = {
        &&O_PUSH, &&O_LDG, &&O_STG, &&O_LDL, &&O_STL, &&O_LEAG, &&O_LEAL, &&O_IDX, &&O_OFF, &&O_LDI, &&O_STI, &&O_DUP, &&O_POP, &&O_ZERO,
        &&O_ADD, &&O_SUB, &&O_MUL, &&O_DIV, &&O_MOD, &&O_FMUL, &&O_FDIV, &&O_AND, &&O_OR, &&O_XOR, &&O_SHL, &&O_SHR, &&O_NEG, &&O_NOT, &&O_LNOT,
        &&O_EQ, &&O_NE, &&O_LT, &&O_LE, &&O_GT, &&O_GE, &&O_CAT, &&O_I2F, &&O_F2I, &&O_BAD,
        &&O_JMP, &&O_JZ, &&O_JNZ, &&O_JZK, &&O_JNZK, &&O_CALL, &&O_CALLI, &&O_NATIVE, &&O_RET, &&O_RETV,
        &&J_LDL_LDL, &&J_LDL_PUSH, &&J_LDG_LDL, &&J_IDX_LDI, &&J_AT_L, &&J_AT_L_LDI, &&J_AT_K, &&J_PUSH_ADD, &&J_PUSH_SUB, &&J_OFF_LDI,
        &&J_EQ_JZ, &&J_NE_JZ, &&J_LT_JZ, &&J_LE_JZ, &&J_GT_JZ, &&J_GE_JZ, &&J_PUSH_EQ_JZ, &&J_PUSH_STL, &&J_LDL_IDX };
#define NEXT goto *go[*pc++]
#define OUTSIDE(i, n) { fail("array index " + std::to_string(i) + " outside 0.." + std::to_string((n) - 1)); return; }
    int fn;
    NEXT;
    O_PUSH: *sp++ = *pc++; NEXT;
    O_LDG: *sp++ = g[*pc++]; NEXT;
    O_STG: g[*pc++] = *--sp; NEXT;
    O_LDL: *sp++ = fp[*pc++]; NEXT;
    O_STL: fp[*pc++] = *--sp; NEXT;
    O_LEAG: *sp++ = *pc++; NEXT;
    O_LEAL: *sp++ = LOCAL + (int32_t)(fp - base) + *pc++; NEXT;
    O_IDX: { int32_t n = pc[0], i = *--sp; if ((i < 0 || i >= n) && n) OUTSIDE(i, n) sp[-1] += i * pc[1]; pc += 2; NEXT; }
    O_OFF: sp[-1] += *pc++; NEXT;
    O_LDI: { int32_t *q = at(sp[-1]); if (!q) { fail("bad reference"); return; } sp[-1] = *q; NEXT; }
    O_STI: { int32_t v = sp[-1], *q = at(sp[-2]); sp -= 2; if (!q) { fail("bad reference"); return; } *q = v; NEXT; }
    O_DUP: *sp = sp[-1]; sp++; NEXT;
    O_POP: sp--; NEXT;
    O_ZERO: { std::fill_n(fp + pc[0], pc[1], 0); pc += 2; NEXT; }
#define BIN(op, ex) op: { int32_t y = *--sp; int32_t &x = sp[-1]; x = (int32_t)(ex); NEXT; }
    BIN(O_ADD, (uint32_t)x + (uint32_t)y)
    BIN(O_SUB, (uint32_t)x - (uint32_t)y)
    BIN(O_MUL, (uint32_t)x * (uint32_t)y)
    BIN(O_AND, x & y) BIN(O_OR, x | y) BIN(O_XOR, x ^ y)
    BIN(O_SHL, (uint32_t)x << (y & 31)) BIN(O_SHR, x >> (y & 31))
    BIN(O_EQ, x == y) BIN(O_NE, x != y) BIN(O_LT, x < y) BIN(O_LE, x <= y) BIN(O_GT, x > y) BIN(O_GE, x >= y)
    BIN(O_FMUL, ((int64_t)x * y) >> 12)
    O_DIV: O_MOD: O_FDIV: {
        int32_t o = pc[-1], y = *--sp;
        if (!y) { fail("division by zero"); return; }
        int32_t &x = sp[-1];
        x = o == ::gx::O_FDIV ? (int32_t)(((int64_t)x << 12) / y) : y == -1 ? (o == ::gx::O_DIV ? (int32_t)(0u - (uint32_t)x) : 0) : o == ::gx::O_DIV ? x / y : x % y;
        NEXT;
    }
    O_CAT: { int32_t y = *--sp; sp[-1] = str(cstr(sp[-1]) + cstr(y)); NEXT; }
    O_NEG: sp[-1] = (int32_t)(0u - (uint32_t)sp[-1]); NEXT;
    O_NOT: sp[-1] = ~sp[-1]; NEXT;
    O_LNOT: sp[-1] = !sp[-1]; NEXT;
    O_I2F: sp[-1] = (int32_t)((uint32_t)sp[-1] << 12); NEXT;
    O_F2I: sp[-1] = sp[-1] / 4096; NEXT;
    O_JMP: pc = c + *pc; if (--left <= 0) { fail("script ran too long"); return; } NEXT;
    O_JZ: pc = *--sp ? pc + 1 : c + *pc; NEXT;
    O_JNZ: pc = *--sp ? c + *pc : pc + 1; if (--left <= 0) { fail("script ran too long"); return; } NEXT;
    O_JZK: if (!sp[-1]) pc = c + *pc; else { sp--; pc++; } NEXT;
    O_JNZK: if (sp[-1]) { sp[-1] = 1; pc = c + *pc; } else { sp--; pc++; } NEXT;
    O_CALLI: fn = *--sp; pc++; goto enter;
    O_CALL: fn = *pc++;
    enter: {
        if (fn < 0 || fn >= (int)fast.size() || fast[fn].pc < 0) { fail("call to a missing function"); return; }
        if (t.fr.size() > 400) { fail("calls nested too deeply"); return; }
        if (--left <= 0) { fail("script ran too long"); return; }
        const Fast &f = fast[fn];
        t.fr.push_back({t.fn, (int)(pc - c), (int)(fp - base)});
        if (!entered.empty()) entered[fn]++;
        if (trace && trace->size() < 200000) trace->push_back((int)std::min<size_t>(t.fr.size(), 1000) << 20 | fn);
        fp = sp - f.args;
        if (end - fp < f.frame + ROOM) {
            size_t s = sp - base, b = fp - base;
            t.st.resize(t.st.size() * 2 + f.frame + ROOM);
            base = t.st.data(); sp = base + s; fp = base + b; end = base + t.st.size();
        }
        std::fill(sp, fp + f.frame, 0);
        sp = fp + f.frame;
        t.fn = fn; pc = c + f.pc;
        PROF(gxFn = fn;)
        NEXT;
    }
    O_NATIVE: {
        fn = *pc++;
        const Fast &f = fast[fn];
        calls[fn]++;
        int32_t args[24] = {};
        sp -= f.params;
        for (int i = 0; i < f.params && i < 24; i++) args[i] = sp[i];
        t.pc = (int)(pc - c);
        PROF(gxNative = fn;)
        int32_t r = bound[fn] ? bound[fn](*this, t, args) : 0;
        PROF(gxNative = 0;)
        if (f.ret) *sp++ = r;
        if (--left <= 0) { fail("script ran too long"); return; }
        if (t.yield || t.done) { keep(); return; }
        NEXT;
    }
    O_RET: O_RETV: {
        int32_t v = pc[-1] == ::gx::O_RETV ? sp[-1] : 0;
        sp = fp;
        if (t.fr.empty()) { t.result = v; t.done = true; keep(); return; }
        bool has = fast[t.fn].ret;
        auto &q = t.fr.back();
        t.fn = q.fn; pc = c + q.pc; fp = base + q.fp;
        PROF(gxFn = t.fn;)
        t.fr.pop_back();
        if (has) *sp++ = v;
        NEXT;
    }
    O_BAD: fail("bad instruction"); return;
    // ---- joined instructions: pc stands behind the first opcode word
    J_LDL_LDL: sp[0] = fp[pc[0]]; sp[1] = fp[pc[2]]; sp += 2; pc += 3; NEXT;
    J_LDL_PUSH: sp[0] = fp[pc[0]]; sp[1] = pc[2]; sp += 2; pc += 3; NEXT;
    J_LDG_LDL: sp[0] = g[pc[0]]; sp[1] = fp[pc[2]]; sp += 2; pc += 3; NEXT;
    J_IDX_LDI: {
        int32_t n = pc[0], i = *--sp;
        if ((i < 0 || i >= n) && n) OUTSIDE(i, n)
        int32_t *q = at(sp[-1] + i * pc[1]);
        if (!q) { fail("bad reference"); return; }
        sp[-1] = *q; pc += 3; NEXT;
    }
    J_AT_L: { int32_t i = fp[pc[2]], n = pc[4]; if ((i < 0 || i >= n) && n) OUTSIDE(i, n) *sp++ = pc[0] + i * pc[5]; pc += 6; NEXT; }
    J_AT_K: { int32_t i = pc[2], n = pc[4]; if ((i < 0 || i >= n) && n) OUTSIDE(i, n) *sp++ = pc[0] + i * pc[5]; pc += 6; NEXT; }
    J_AT_L_LDI: {
        int32_t i = fp[pc[2]], n = pc[4];
        if ((i < 0 || i >= n) && n) OUTSIDE(i, n)
        int32_t a = pc[0] + i * pc[5];
        if (a < 0 || a >= gn) { fail("bad reference"); return; }
        *sp++ = g[a]; pc += 7; NEXT;
    }
    J_LDL_IDX: { int32_t i = fp[pc[0]], n = pc[2]; if ((i < 0 || i >= n) && n) OUTSIDE(i, n) sp[-1] += i * pc[3]; pc += 4; NEXT; }
    J_PUSH_ADD: sp[-1] = (int32_t)((uint32_t)sp[-1] + (uint32_t)pc[0]); pc += 2; NEXT;
    J_PUSH_SUB: sp[-1] = (int32_t)((uint32_t)sp[-1] - (uint32_t)pc[0]); pc += 2; NEXT;
    J_PUSH_STL: fp[pc[2]] = pc[0]; pc += 3; NEXT;
    J_OFF_LDI: { int32_t *q = at(sp[-1] + pc[0]); if (!q) { fail("bad reference"); return; } sp[-1] = *q; pc += 2; NEXT; }
    J_PUSH_EQ_JZ: pc = *--sp == pc[0] ? pc + 4 : c + pc[3]; NEXT;
#define TEST(op, cmp) op: sp -= 2; pc = sp[0] cmp sp[1] ? pc + 2 : c + pc[1]; NEXT;
    TEST(J_EQ_JZ, ==) TEST(J_NE_JZ, !=) TEST(J_LT_JZ, <) TEST(J_LE_JZ, <=) TEST(J_GT_JZ, >) TEST(J_GE_JZ, >=)
#undef TEST
#undef BIN
#undef NEXT
#undef OUTSIDE
}
int32_t VM::call(const std::string &fn, const std::vector<int32_t> &args) {
    auto it = funcId.find(fn);
    if (it == funcId.end()) { if (onError) { Thread t; } return 0; }
    Thread t = start(it->second, args);
    run(t);
    return t.result;
}

} // namespace gx
