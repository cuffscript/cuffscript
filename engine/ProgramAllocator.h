#pragma once

// A replacement for the global `operator new` and `operator delete`, for a program that runs CuffScript and little else.
// Include it in exactly one source file of the program; the engine itself neither needs nor includes it.
//
// Running a script makes and drops a great many small blocks (a text, a list, an object's fields), nearly all of them on
// one thread. The heap of the C library has to be ready for any number of threads and any size, and on Windows a block
// costs it some forty nanoseconds. Here a small block of the first thread comes from a list of free blocks of its size,
// which takes a few instructions. Everything else (large blocks, other threads, platforms not named below) goes to malloc.
//
// Small blocks live in one range of addresses that is reserved at the start, so that `operator delete` can tell whose a
// block is by its address. The range is handed out in pages of one block size. Memory of the range is reused, never
// given back to the system while the program runs.

#include "common/Attributes.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

// Not under a sanitizer, which has to see every block, nor where blocks of a known thread cannot be told cheaply.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(CUFF_NO_PROGRAM_ALLOCATOR)
#define CUFF_PROGRAM_ALLOCATOR 0
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
#define CUFF_PROGRAM_ALLOCATOR 0
#endif
#endif
#ifndef CUFF_PROGRAM_ALLOCATOR
#if (defined(_WIN32) || defined(__linux__)) && UINTPTR_MAX > 0xFFFFFFFFu
#define CUFF_PROGRAM_ALLOCATOR 1
#else
#define CUFF_PROGRAM_ALLOCATOR 0
#endif
#endif

#if CUFF_PROGRAM_ALLOCATOR

#if defined(__linux__)
#include <sys/mman.h>
#include <sys/resource.h>
#endif

namespace cuff::program_allocator
{

    constexpr size_t kStep = 16;                       // blocks are multiples of this, and aligned to it
    constexpr size_t kLargest = 512;                   // a larger block is malloc's
    constexpr size_t kClasses = kLargest / kStep + 1;
    constexpr size_t kPageBytes = size_t(64) << 10;
    constexpr size_t kPages = size_t(1) << 16;         // 4 GiB of addresses
    constexpr size_t kRangeBytes = kPageBytes * kPages;
    constexpr size_t kCommitPages = 16;                // the system is asked for memory this many pages at a time

    struct FreeBlock
    {
        FreeBlock *next;
    };

    struct State
    {
        uintptr_t base = 0;
        FreeBlock *free[kClasses] = {};
        char *fresh[kClasses] = {};    // the part of the newest page of a size that was never handed out
        char *freshEnd[kClasses] = {};
        size_t pagesUsed = 0;
        size_t pagesReady = 0;
        bool started = false;
        std::atomic<FreeBlock *> returned{nullptr}; // blocks that another thread let go of
        uint8_t classOf[kPages] = {};
    };

    // Constant-initialized, so nothing in it may need a constructor to run: the first allocation can come before any does.
    inline State state;

#if defined(_WIN32)
    inline unsigned long owner = 0;

    CUFF_ALWAYS_INLINE unsigned long threadId()
    {
#if defined(__x86_64__) && defined(__GNUC__)
        unsigned id;
        __asm__("movl %%gs:0x48, %0" : "=r"(id)); // what GetCurrentThreadId reads
        return id;
#elif defined(_M_X64) && defined(_MSC_VER)
        return __readgsdword(0x48);
#else
        return GetCurrentThreadId();
#endif
    }

    CUFF_ALWAYS_INLINE bool mine() { return threadId() == owner; }
    inline void own() { owner = GetCurrentThreadId(); }

    inline void *reserveRange() { return VirtualAlloc(nullptr, kRangeBytes, MEM_RESERVE, PAGE_READWRITE); }
    inline bool commit(void *at, size_t bytes) { return VirtualAlloc(at, bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr; }
#else
    inline thread_local bool owns = false;

    CUFF_ALWAYS_INLINE bool mine() { return owns; }
    inline void own() { owns = true; }

    inline void *reserveRange()
    {
        // Where the addresses of a process are limited (ulimit -v), the range would take them from everything else.
        struct rlimit addresses;
        if (getrlimit(RLIMIT_AS, &addresses) != 0 || addresses.rlim_cur != RLIM_INFINITY)
            return nullptr;
        void *at = mmap(nullptr, kRangeBytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        return at == MAP_FAILED ? nullptr : at;
    }
    inline bool commit(void *at, size_t bytes) { return mprotect(at, bytes, PROT_READ | PROT_WRITE) == 0; }
#endif

    // The first page boundary in the range: mmap aligns to its own page size only.
    inline void start()
    {
        state.started = true;
        void *at = reserveRange();
        if (!at)
            return;
        const uintptr_t raw = reinterpret_cast<uintptr_t>(at);
        const uintptr_t aligned = (raw + kPageBytes - 1) & ~uintptr_t(kPageBytes - 1);
        if (aligned != raw)
            state.pagesUsed = state.pagesReady = 0;
        state.base = aligned;
        own();
    }

    CUFF_ALWAYS_INLINE bool inRange(const void *p)
    {
        return reinterpret_cast<uintptr_t>(p) - state.base < kRangeBytes - kPageBytes && state.base != 0;
    }

    CUFF_ALWAYS_INLINE size_t classOf(const void *p)
    {
        return state.classOf[(reinterpret_cast<uintptr_t>(p) - state.base) / kPageBytes];
    }

    // No free block of this size: one that another thread returned, a fresh one, or null when the range has no more.
    CUFF_NOINLINE inline void *refill(size_t c)
    {
        State &s = state;
        if (s.returned.load(std::memory_order_relaxed))
        {
            FreeBlock *list = s.returned.exchange(nullptr, std::memory_order_acquire);
            while (list)
            {
                FreeBlock *next = list->next;
                const size_t of = classOf(list);
                list->next = s.free[of];
                s.free[of] = list;
                list = next;
            }
            if (FreeBlock *block = s.free[c])
            {
                s.free[c] = block->next;
                return block;
            }
        }
        const size_t bytes = c * kStep;
        if (static_cast<size_t>(s.freshEnd[c] - s.fresh[c]) < bytes)
        {
            if (s.pagesUsed == s.pagesReady)
            {
                if (s.pagesReady + kCommitPages >= kPages ||
                    !commit(reinterpret_cast<void *>(s.base + s.pagesReady * kPageBytes), kCommitPages * kPageBytes))
                    return nullptr;
                s.pagesReady += kCommitPages;
            }
            s.classOf[s.pagesUsed] = static_cast<uint8_t>(c);
            s.fresh[c] = reinterpret_cast<char *>(s.base + s.pagesUsed * kPageBytes);
            s.freshEnd[c] = s.fresh[c] + kPageBytes;
            ++s.pagesUsed;
        }
        void *block = s.fresh[c];
        s.fresh[c] += bytes;
        return block;
    }

    CUFF_NOINLINE inline void *general(size_t n)
    {
        if (!state.started)
        {
            start();
            if (state.base && n <= kLargest)
                if (void *p = refill(n == 0 ? 1 : (n + kStep - 1) / kStep))
                    return p;
        }
        for (;;)
        {
            if (void *p = std::malloc(n == 0 ? 1 : n))
                return p;
            const std::new_handler handler = std::get_new_handler();
            if (!handler)
                throw std::bad_alloc();
            handler();
        }
    }

    CUFF_NOINLINE inline void returnFromElsewhere(void *p) noexcept
    {
        FreeBlock *block = static_cast<FreeBlock *>(p);
        block->next = state.returned.load(std::memory_order_relaxed);
        while (!state.returned.compare_exchange_weak(block->next, block, std::memory_order_release, std::memory_order_relaxed))
        {
        }
    }

    CUFF_ALWAYS_INLINE void *allocate(size_t n)
    {
        if (CUFF_LIKELY(n - 1 < kLargest && mine()))
        {
            const size_t c = (n + kStep - 1) / kStep;
            if (FreeBlock *block = state.free[c]; CUFF_LIKELY(block != nullptr))
            {
                state.free[c] = block->next;
                return block;
            }
            if (void *p = refill(c))
                return p;
        }
        return general(n);
    }

    CUFF_ALWAYS_INLINE void release(void *p) noexcept
    {
        if (CUFF_LIKELY(inRange(p)))
        {
            if (CUFF_UNLIKELY(!mine()))
            {
                returnFromElsewhere(p);
                return;
            }
            FreeBlock *block = static_cast<FreeBlock *>(p);
            FreeBlock *&head = state.free[classOf(p)];
            block->next = head;
            head = block;
            return;
        }
        // What is outside the range came from malloc. GCC sees `operator new` and this `free` when it inlines one of the two.
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
        std::free(p);
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic pop
#endif
    }

}

void *operator new(std::size_t n) { return cuff::program_allocator::allocate(n); }
void operator delete(void *p) noexcept { cuff::program_allocator::release(p); }
void operator delete(void *p, std::size_t) noexcept { cuff::program_allocator::release(p); }

#endif
