#ifndef _VM_CACHE_H
#define _VM_CACHE_H

#include "types.h"

// Cache maintenance for memory shared with a non-coherent observer (the GPU,
// which reads the framebuffer and mailbox buffers straight from RAM) and for
// pages we fill with code. The Pi 3B's Cortex-A53 has 64-byte cache lines.
#define CACHE_LINE 64

// Function 1 -- clean the data cache for [va, va+len) to the Point of
// Coherency, then a dsb sy. Use before handing a buffer to the GPU, so our
// cached writes are in RAM where the GPU will read them.
static inline void dcache_clean_poc(const volatile void* va, uint64 len) {
    for (uint64 a = (uint64)va & ~(uint64)(CACHE_LINE - 1);
         a < (uint64)va + len; a += CACHE_LINE)
        asm volatile("dc cvac, %0" :: "r"(a) : "memory");
    asm volatile("dsb sy" ::: "memory");
}

// Function 2 -- invalidate the data cache for [va, va+len) to the PoC, between
// two dsb sy barriers. The leading barrier orders whatever told us the GPU is
// done (e.g. a mailbox read) before the invalidation; the trailing one ensures
// the invalidation completes before we read the buffer. Use after the GPU has
// written a reply back into RAM, so we read RAM and not our stale cache.
static inline void dcache_inval_poc(const volatile void* va, uint64 len) {
    asm volatile("dsb sy" ::: "memory");
    for (uint64 a = (uint64)va & ~(uint64)(CACHE_LINE - 1);
         a < (uint64)va + len; a += CACHE_LINE)
        asm volatile("dc ivac, %0" :: "r"(a) : "memory");
    asm volatile("dsb sy" ::: "memory");
}

// Function 3 -- make freshly written instructions in [va, va+len) fetchable:
// clean the data cache to the Point of Unification, invalidate the whole
// instruction cache, and barrier so later fetches see the new code. Use after
// writing code into a page (e.g. loading an ELF) with the caches on.
static inline void icache_sync_pou(const volatile void* va, uint64 len) {
    for (uint64 a = (uint64)va & ~(uint64)(CACHE_LINE - 1);
         a < (uint64)va + len; a += CACHE_LINE)
        asm volatile("dc cvau, %0" :: "r"(a) : "memory");
    asm volatile("dsb ish" ::: "memory");
    asm volatile("ic iallu" ::: "memory");   // invalidate the entire I-cache to PoU
    asm volatile("dsb ish" ::: "memory");
    asm volatile("isb" ::: "memory");
}

#endif  // _VM_CACHE_H
