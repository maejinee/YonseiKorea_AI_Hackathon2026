// cpp/bots/a4/fast_alloc.hpp — size-class free-list allocator that replaces the global operator new / delete.
// Decisions are unchanged (the bot never looks at addresses); only malloc/free cost goes away:
// a4::base_decide makes ~230 heap allocations per call (~490 per simulated rollout turn).
// Use: #include it in exactly ONE translation unit of a SINGLE-THREADED program (the kit submission main.cpp).
// Never include it in the multi-threaded arena / paired builds.
// Blocks of 1..2048 bytes come from 1 MiB chunks and are recycled per 16-byte size class (never returned to the
// OS; the bot's live heap is small). Larger requests go to malloc. Every block carries a 16-byte header (class id),
// so user pointers stay 16-byte aligned (= max_align_t). Aligned new (align_val_t) keeps the library default.
#pragma once
#include <cstddef>
#include <cstdlib>
#include <new>

namespace fast_alloc {
constexpr std::size_t HDR = 16;
constexpr std::size_t MAXS = 2048;          // largest pooled request (bytes)
constexpr std::size_t NCLS = MAXS / 16;     // classes 1..NCLS (class c = user size 16*c)
constexpr std::size_t CHUNK = std::size_t(1) << 20;
struct Node { Node* next; };
inline Node* heads[NCLS + 1];
inline char* cur = nullptr;
inline char* lim = nullptr;

inline void* alloc(std::size_t n) {
    if (n - 1 < MAXS) {                     // 1..MAXS (n == 0 wraps and takes the malloc path)
        const std::size_t c = (n + 15) >> 4;
        if (Node* f = heads[c]) { heads[c] = f->next; return f; }
        const std::size_t sz = HDR + (c << 4);
        if (std::size_t(lim - cur) < sz) {
            char* p = static_cast<char*>(std::malloc(CHUNK));
            if (!p) throw std::bad_alloc();
            cur = p;                        // the tail of the old chunk (< HDR + MAXS bytes) is abandoned
            lim = p + CHUNK;
        }
        char* b = cur;
        cur += sz;
        *reinterpret_cast<std::size_t*>(b) = c;
        return b + HDR;
    }
    char* b = static_cast<char*>(std::malloc(n + HDR));
    if (!b) throw std::bad_alloc();
    *reinterpret_cast<std::size_t*>(b) = 0;
    return b + HDR;
}
inline void dealloc(void* p) noexcept {
    if (!p) return;
    char* b = static_cast<char*>(p) - HDR;
    const std::size_t c = *reinterpret_cast<std::size_t*>(b);
    if (c == 0) { std::free(b); return; }
    Node* f = static_cast<Node*>(p);        // the link lives in the user area; the header keeps the class
    f->next = heads[c];
    heads[c] = f;
}
}  // namespace fast_alloc

void* operator new(std::size_t n) { return fast_alloc::alloc(n); }
void* operator new[](std::size_t n) { return fast_alloc::alloc(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    try { return fast_alloc::alloc(n); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
    try { return fast_alloc::alloc(n); } catch (...) { return nullptr; }
}
void operator delete(void* p) noexcept { fast_alloc::dealloc(p); }
void operator delete[](void* p) noexcept { fast_alloc::dealloc(p); }
void operator delete(void* p, std::size_t) noexcept { fast_alloc::dealloc(p); }
void operator delete[](void* p, std::size_t) noexcept { fast_alloc::dealloc(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { fast_alloc::dealloc(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { fast_alloc::dealloc(p); }
