// Galaxy script compiler and virtual machine. Runs the scripts of the user's own map files.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace gx {

enum Kind : uint8_t { T_VOID, T_INT, T_BOOL, T_FIXED, T_STRING, T_TEXT, T_HANDLE, T_STRUCT, T_ARRAY, T_REF, T_FUNC, T_NULL };

struct Type {
    Kind k;
    int sub = -1;        // struct index, or element type of an array / reference
    int n = 0;           // array length
    int size = 1;        // in slots
    std::string name;
};

struct Field { std::string name; int type, off; };
struct Struct { std::string name; std::vector<Field> f; int size = 0; };

struct Func {
    std::string name;
    int ret = 0;
    std::vector<int> params;
    std::vector<std::string> pnames;
    bool native = false, defined = false, implied = false;   // implied: called without a declaration
    int pc = -1, frame = 0, argSlots = 0;
};

struct Thread {
    std::vector<int32_t> st;
    struct Frame { int fn, pc, fp; };
    std::vector<Frame> fr;
    int pc = 0, fp = 0, fn = -1;
    bool done = false, failed = false, yield = false;
    int64_t wake = 0;            // host clock
    int32_t result = 0;
    int host = -1;               // host data (trigger instance)
    int64_t ops = 0;
};

class VM {
public:
    using Native = std::function<int32_t(VM &, Thread &, const int32_t *)>;

    std::vector<Type> types;
    std::vector<Struct> structs;
    std::vector<Func> funcs;
    std::unordered_map<std::string, int> funcId;
    std::vector<int32_t> mem;                    // globals
    std::vector<uint16_t> slot;                  // the declared type of every global slot: an index into slotName
    std::vector<std::string> slotName;
    std::vector<int32_t> code;
    std::vector<int32_t> lineOf;                 // file << 20 | line, per code word
    std::vector<std::string> files;
    std::vector<Native> bound;                   // per function, natives only
    std::vector<int64_t> calls;                  // how often each native ran
    std::vector<std::string> errors;

    VM();
    // resolves an include name to source text; returns false when unknown
    std::function<bool(const std::string &, std::string &)> loader;
    bool compile(const std::string &entry);
    void bind(const std::string &name, Native f);
    void rejoin() { fast.clear(); }                          // after binding a built-in twin for a script function
    int initFunc = -1;
    std::unordered_map<std::string, int> globalAt;   // where the script keeps its variables

    // strings are interned: equal text means equal id. 0 is null.
    int32_t str(const std::string &s);
    const std::string &cstr(int32_t id) const { return pool[id > 0 && id < (int)pool.size() ? id : 0]; }

    Thread start(int fn, const std::vector<int32_t> &args = {});
    void run(Thread &t, int64_t maxOps = 3000000000LL);      // until done, yield or failure
    int32_t call(const std::string &fn, const std::vector<int32_t> &args = {});
    std::string where(const Thread &t) const;
    std::function<void(Thread &, const std::string &)> onError;
    std::vector<int64_t> entered;                // when sized to funcs: how often each script function ran
    std::vector<int> *trace = nullptr;           // when set: every function entered, in order (nesting << 20 | function)

private:
    struct Fast { int pc, frame, args, params; bool ret; };
    std::vector<int32_t> plain;                  // the code before neighbours were joined
    std::vector<Fast> fast;                      // what a call needs to know, filled at the first run
    void join();
    std::vector<std::string> pool;
    std::unordered_map<std::string, int32_t> poolId;
    friend struct Compiler;
};

inline int32_t fx(double v) { return (int32_t)(v * 4096.0 + (v < 0 ? -0.5 : 0.5)); }
inline double fl(int32_t v) { return v / 4096.0; }

} // namespace gx
