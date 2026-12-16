// Small pieces of memory for the Switch build. The system library has one slow lock around all of malloc, and the game and the picture thread
// stood in line for it: this hands out pieces up to 512 bytes from lists that belong to each thread. Larger ones go to malloc as before.
// The graphics driver asks for whole pages, tens of thousands of times while textures are loaded, and malloc searches long lists for each:
// pages come from a region of their own (the linker sends memalign and free here, see build_nx.sh).
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <malloc.h>
#include <map>
#include <new>
#include <set>
#include <switch.h>

extern "C" { void *__real_memalign(size_t a, size_t n); void __real_free(void *p); extern char *fake_heap_start, *fake_heap_end; }

namespace {
const size_t ARENA = 384u << 20, PAGE = 1u << 16, KINDS = 32, BATCH = 64;
struct Piece { Piece *next; };
struct Own { Piece *list[KINDS]; unsigned count[KINDS]; char *at[KINDS], *end[KINDS]; };
struct Shared { std::atomic_flag busy = ATOMIC_FLAG_INIT; Piece *bunch = nullptr; };       // bunches of BATCH pieces; the first piece of each also points to the next bunch
Shared shared[KINDS];
thread_local Own own;                                           // all zero at the start
std::atomic<char *> arena{nullptr};
std::atomic<size_t> used{0};
std::atomic<int> starting{0};

void lock(Shared &s) { for (int i = 0; s.busy.test_and_set(std::memory_order_acquire); ) if (++i > 2000) svcSleepThread(10000); }
void unlock(Shared &s) { s.busy.clear(std::memory_order_release); }
char *page() {
    char *a = arena.load(std::memory_order_acquire);
    if (!a) {
        if (!starting.exchange(1)) { a = (char *)__real_memalign(PAGE, ARENA); arena.store(a ? a : (char *)1, std::memory_order_release); }
        else while (!(a = arena.load(std::memory_order_acquire))) {}
    }
    if (a <= (char *)1) return nullptr;
    size_t o = used.fetch_add(PAGE);
    return o + PAGE <= ARENA ? a + o : nullptr;
}
void *take(size_t n) {
    size_t k = n ? (n - 1) >> 4 : 0;
    Own &o = own;
    if (Piece *p = o.list[k]) { o.list[k] = p->next; o.count[k]--; return p; }
    if (__atomic_load_n(&shared[k].bunch, __ATOMIC_RELAXED)) {
        lock(shared[k]);
        Piece *b = shared[k].bunch;
        if (b) shared[k].bunch = ((Piece **)b)[1];
        unlock(shared[k]);
        if (b) { o.list[k] = b->next; o.count[k] = BATCH - 1; return b; }
    }
    size_t size = (k + 1) << 4;
    if (o.at[k] + size > o.end[k]) {
        char *p = page();
        if (!p) return nullptr;
        *(size_t *)p = k;                                       // a page holds one size, named at its start
        o.at[k] = p + 64; o.end[k] = p + PAGE;
    }
    void *p = o.at[k];
    o.at[k] += size;
    return p;
}
void give(void *q) {
    size_t k = *(size_t *)((uintptr_t)q & ~(uintptr_t)(PAGE - 1));
    Own &o = own;
    Piece *p = (Piece *)q;
    p->next = o.list[k]; o.list[k] = p;
    if (++o.count[k] < BATCH * 4) return;
    Piece *b = o.list[k], *e = b;                               // what one thread makes and another lets go has to find its way back
    for (size_t i = 1; i < BATCH; i++) e = e->next;
    o.list[k] = e->next; o.count[k] -= BATCH; e->next = nullptr;
    lock(shared[k]);
    ((Piece **)b)[1] = shared[k].bunch; shared[k].bunch = b;
    unlock(shared[k]);
}
bool ours(void *p) { char *a = arena.load(std::memory_order_relaxed); return a > (char *)1 && (char *)p >= a && (char *)p < a + ARENA; }
}

// ---------------------------------------------------------------- whole pages
namespace {
Mutex pagesLock;
char *region = nullptr;
uint32_t regionPages = 0, pagesUsed = 0, *lengthAt = nullptr;    // lengthAt: pages of the piece that starts here
std::map<uint32_t, uint32_t> *byPlace;                          // free pieces: start, pages
std::set<std::pair<uint32_t, uint32_t>> *bySize;                // pages, start
}
extern "C" void *__wrap_memalign(size_t a, size_t n) {
    if (a != 0x1000) return __real_memalign(a, n);
    mutexLock(&pagesLock);
    if (!byPlace) {
        byPlace = new std::map<uint32_t, uint32_t>; bySize = new std::set<std::pair<uint32_t, uint32_t>>;
        size_t want = std::min<size_t>(1024u << 20, (size_t)(fake_heap_end - fake_heap_start) / 3) & ~(size_t)0xFFFF;
        lengthAt = (uint32_t *)calloc(want >> 12, 4);
        if (lengthAt && (region = (char *)__real_memalign(0x10000, want))) { regionPages = (uint32_t)(want >> 12); byPlace->emplace(0, regionPages); bySize->emplace(regionPages, 0); }
    }
    uint32_t k = (uint32_t)((n + 0xFFF) >> 12);
    if (!k) k = 1;
    void *out = nullptr;
    auto i = bySize->lower_bound({k, 0});
    if (i != bySize->end()) {
        uint32_t len = i->first, at = i->second;
        bySize->erase(i); byPlace->erase(at);
        if (len > k) { byPlace->emplace(at + k, len - k); bySize->emplace(len - k, at + k); }
        lengthAt[at] = k; pagesUsed += k;
        out = region + ((size_t)at << 12);
    }
    mutexUnlock(&pagesLock);
    return out ? out : __real_memalign(a, n);
}
extern "C" void __wrap_free(void *p) {
    if (!region || (char *)p < region || (char *)p >= region + ((size_t)regionPages << 12)) { __real_free(p); return; }
    mutexLock(&pagesLock);
    uint32_t at = (uint32_t)(((char *)p - region) >> 12), k = lengthAt[at];
    lengthAt[at] = 0; pagesUsed -= k;
    auto next = byPlace->lower_bound(at);
    if (next != byPlace->end() && next->first == at + k) { k += next->second; bySize->erase({next->second, next->first}); next = byPlace->erase(next); }
    if (next != byPlace->begin()) { auto was = std::prev(next); if (was->first + was->second == at) { at = was->first; k += was->second; bySize->erase({was->second, was->first}); byPlace->erase(was); } }
    byPlace->emplace(at, k); bySize->emplace(k, at);
    mutexUnlock(&pagesLock);
}
// Bytes taken out of the whole heap, in pieces of any kind.
size_t heapUsed() { return mallinfo().uordblks - (arena.load() > (char *)1 ? ARENA - std::min(used.load(), ARENA) : 0) - ((size_t)(regionPages - pagesUsed) << 12); }
size_t heapPictures() { return (size_t)pagesUsed << 12; }

void *operator new(size_t n) {
    if (n <= KINDS * 16) if (void *p = take(n)) return p;
    if (void *p = malloc(n)) return p;
    throw std::bad_alloc();
}
void *operator new[](size_t n) { return operator new(n); }
void *operator new(size_t n, const std::nothrow_t &) noexcept { if (n <= KINDS * 16) if (void *p = take(n)) return p; return malloc(n); }
void *operator new[](size_t n, const std::nothrow_t &t) noexcept { return operator new(n, t); }
void operator delete(void *p) noexcept { if (!p) return; if (ours(p)) give(p); else free(p); }
void operator delete[](void *p) noexcept { operator delete(p); }
void operator delete(void *p, size_t) noexcept { operator delete(p); }
void operator delete[](void *p, size_t) noexcept { operator delete(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { operator delete(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { operator delete(p); }
