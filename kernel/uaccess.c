#include "uaccess.h"
#include "memlayout.h"       // USER_STACK_TOP (top of the user half)
#include "vm/mmu_map.h"      // pagetable_walk(), pagetable_t
#include "vm/mmu_macros.h"   // PAGE_ALIGN_DOWN, PAGE_SIZE
#include "vm/mmu_regs.h"     // DESC_VALID, DESC_PAGE, DESC_AP_*

// One user page is OK iff it is mapped as a page, EL0 may access it, and -- when
// need_write -- EL0 may write it. EL0 has access only when the AP field is
// AP_ALL_RW or AP_ALL_RO, and may write only when it is AP_ALL_RW. (DESC_AP_ALL_RO
// is both AP bits set, so masking with it extracts the whole field.)
static int user_page_ok(pagetable_t pt, uint64 va, bool need_write) {
    uint64* leaf = pagetable_walk(pt, va);
    if (!leaf) return -1;                                   // no leaf: unmapped
    uint64 desc = *leaf;
    if (!(desc & DESC_VALID) || !(desc & DESC_PAGE)) return -1;
    uint64 ap = desc & DESC_AP_ALL_RO;
    if (ap != DESC_AP_ALL_RW && ap != DESC_AP_ALL_RO) return -1;  // EL0 no access
    if (need_write && ap != DESC_AP_ALL_RW) return -1;           // EL0 cannot write
    return 0;
}

// A user pointer range is OK iff it stays in this process's user half and every
// page it touches is mapped and EL0-accessible (and EL0-writable if need_write)
// in the process's own page table. Returns 0 if the whole range is safe, -1 otherwise.
int user_range_ok(const void* uaddr, uint64 n, bool need_write) {
    uint64 start = (uint64)uaddr;
    uint64 end   = start + n;
    if (n == 0) return 0;                  // empty range: nothing to check
    if (end < start) return -1;            // start + n wrapped around
    if (end > USER_STACK_TOP) return -1;   // reaches into (or past) the kernel half
    pagetable_t pt = (pagetable_t)current_process->top_pt;
    for (uint64 va = PAGE_ALIGN_DOWN(start); va < end; va += PAGE_SIZE) {
        if (user_page_ok(pt, va, need_write) != 0) return -1;
    }
    return 0;
}

int copy_from_user(void* kdst, const void* usrc, uint64 n){
    if(!user_range_ok(usrc, n, false)){
        memcpy(kdst, usrc, n);
        return 0;
    }
    return -1;
};

int copy_to_user(void* udst, const void* ksrc, uint64 n){
    if(!user_range_ok(udst, n, true)){
        memcpy(udst, ksrc, n);
        return 0;
    }
    return -1;
};