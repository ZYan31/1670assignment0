#include "mmu_map.h"
#include "mmu_macros.h"
#include "mmu_regs.h"
#include "kalloc.h"

pagetable_t pagetable_create(void) {
    // unclear where the pagetbable mechanics should go. where each pointer is within each.
    // what exactly is a page within a pagetable.
    return (pagetable_t)kalloc();
}
// Maps one virtual page to one physical page, and allocates any missing
// tables on the way down.
//
// pagetable_t l4: the top-level page table to add the mapping to
// uint64 va: the virtual address of the page to map (page-aligned)
    // used to navigate the tables. Can be high addresses.
// uint64 pa: the physical address of the page to map va to (page-aligned)
    // The actual physical memory location of the page.
    // the last 12 bits of the pa and the va are the same.
// uint64 attr: the descriptor attributes for the new last-level descriptor
//
// returns: 0 on success, or a negative error code if va is already mapped,
// if va or pa is invalid, or if a table cannot be allocated. On failure, the
// page table is unchanged.
int pagetable_add_mapping(pagetable_t l4, uint64 va, uint64 pa, uint64 attr){
    if (va >= (1ULL << 48) || !PAGE_ALIGNED(va)) {return -1;}
    if (pa >= (1ULL << 48) || !PAGE_ALIGNED(pa)) {return -1;}
    // Remember every table we allocate. for each one,
    // the parent slot we wrote and the table itself.
    uint64* undo_slot[3];
    pagetable_t undo_tbl[3];
    int nundo = 0;

    pagetable_t next;
    pagetable_t table = l4;
    for (int lvl = 0; lvl < 3; lvl++) {
        uint64 i = (va >> (39-9*lvl)) & 0x1FF;
        uint64 desc = table[i];
        if (!(desc & DESC_VALID)) {
            next = pagetable_create();
            if (!next) goto fail;
            // fills in the lowest bits 0 and 1 with 1.
            // find the next pointer (mmu_ptr_to_pa(next)), put in slot.
            table[i] = mmu_ptr_to_pa(next) | DESC_TABLE_ATTR;
            undo_slot[nundo] = &table[i];
            undo_tbl[nundo] = next;
            nundo++;
        } else {
            next = (pagetable_t)mmu_pa_to_ptr(desc & DESC_ADDR_MASK);
        }
        table = next;
    }
    uint64 i = (va >> 12) & 0x1FF;
    if(table[i] & DESC_VALID){goto fail;}
    table[i] = pa | attr;
    return 0;

fail:
    // Free the tables we created, deepest first so each slot still lives in a
    // table we have not freed yet. Clear the parent descriptor, then the page.
    for (int k = nundo - 1; k >= 0; k--) {
        *undo_slot[k] = 0;
        kfree(undo_tbl[k]);
    }
    return -1;
}

// Maps a contiguous virtual range to a contiguous physical range.
//
// pagetable_t l4: the top-level page table to add the mappings to
// uint64 va: the virtual address where the range starts (page-aligned)
// uint64 pa: the physical address where the range starts (page-aligned)
// uint64 size: the size of the range in bytes (a multiple of the page size)
// uint64 attr: the descriptor attributes for each new last-level descriptor
//
// returns: 0 on success, or a negative error code if any page in the range
// cannot be mapped.
int pagetable_add_range_mapping(pagetable_t l4, uint64 va, uint64 pa, uint64 size, uint64 attr){
    for(uint64 i = 0; i < size/PAGE_SIZE; i++){
        int q = pagetable_add_mapping(l4, (va + i*PAGE_SIZE), (pa + i*PAGE_SIZE), attr);
        if(q != 0){return q;}
    }
    return 0;
}

// Walks the page table to find the last-level descriptor for va.
//
// pagetable_t l4: the top-level page table to walk
// uint64 va: the virtual address to look up
//
// returns: a pointer to the last-level descriptor for va, or nullptr if va is
// not mapped. To change the mapping, write a new descriptor through this
// pointer, then flush the TLB entry for va.
uint64* pagetable_walk(pagetable_t l4, uint64 va){
    if (va >= (1ULL << 48)) {return nullptr;}  // any byte is fine; walk ignores the offset
    //redundancies in here, can change later.
    pagetable_t next;
    pagetable_t table = l4;
    for (int lvl = 0; lvl < 3; lvl++) {
        uint64 i = (va >> (39-9*lvl)) & 0x1FF;
        uint64 desc = table[i];
        if (!(desc & DESC_VALID) || !(desc & DESC_TABLE)) {return nullptr;}  // valid AND a table
        next = (pagetable_t)mmu_pa_to_ptr(desc & DESC_ADDR_MASK);
        table = next;
    }
    uint64 i = (va >> 12) & 0x1FF;
    return &table[i];
}

// Translates a virtual address into a physical address.
//
// pagetable_t l4: the top-level page table to translate with
// uint64 va: the virtual address to translate (any byte, not just the start
//            of a page)
// uint64* pa: where to store the physical address that va maps to
//
// returns: 0 on success, or a negative error code if va is not mapped.
int pagetable_translate(pagetable_t l4, uint64 va, uint64* pa){
    uint64* slot = pagetable_walk(l4, va);           // slot -> the leaf descriptor
    if (!slot || !(*slot & DESC_VALID) || !(*slot & DESC_PAGE)){ return -1;}  // valid AND a page
    *pa = (*slot & DESC_ADDR_MASK) | (va & 0xFFF);   // write the answer through pa (the OUT pointer)
    return 0;
}

// 1. create a page table;
// 2. map one virtual page to one physical page, allocating any missing tables
//    on the way down, and rejecting duplicate and invalid mappings;
// 3. map a contiguous range of virtual pages to contiguous physical pages;
// 4. walk a page table to find the last-level descriptor for a virtual
//    address; and
// 5. translate a virtual address into a physical address.
