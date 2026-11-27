#ifndef _MMU_MAP_H
#define _MMU_MAP_H

#include "types.h"

// A page table (at any level): a pointer to its 512 descriptors.
typedef uint64 pt_entry_t;
typedef pt_entry_t* pagetable_t;

// Add more typedefs here, if you find them useful (for example, for virtual
// and physical addresses).

// Declare your page table functions here. Write a comment for each one that
// says what it does, what its arguments mean, what it returns, and in which
// cases it fails. Your API needs functions that:
//
// Allocates a zeroed page for a new page table.
//
// returns: the new table, or nullptr if no page is free.
pagetable_t pagetable_create(void);

// Maps one virtual page to one physical page, and allocates any missing
// tables on the way down.
//
// pagetable_t l4: the top-level page table to add the mapping to
// uint64 va: the virtual address of the page to map (page-aligned)
// uint64 pa: the physical address of the page to map va to (page-aligned)
// uint64 attr: the descriptor attributes for the new last-level descriptor
//
// returns: 0 on success, or a negative error code if va is already mapped,
// if va or pa is invalid, or if a table cannot be allocated. On failure, the
// page table is unchanged.
int pagetable_add_mapping(pagetable_t l4, uint64 va, uint64 pa, uint64 attr);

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
int pagetable_add_range_mapping(pagetable_t l4, uint64 va, uint64 pa,
                                uint64 size, uint64 attr);

// Walks the page table to find the last-level descriptor for va.
//
// pagetable_t l4: the top-level page table to walk
// uint64 va: the virtual address to look up
//
// returns: a pointer to the last-level descriptor for va, or nullptr if va is
// not mapped. To change the mapping, write a new descriptor through this
// pointer, then flush the TLB entry for va.
uint64* pagetable_walk(pagetable_t l4, uint64 va);

// Translates a virtual address into a physical address.
//
// pagetable_t l4: the top-level page table to translate with
// uint64 va: the virtual address to translate (any byte, not just the start
//            of a page)
// uint64* pa: where to store the physical address that va maps to
//
// returns: 0 on success, or a negative error code if va is not mapped.
int pagetable_translate(pagetable_t l4, uint64 va, uint64* pa);

// 1. create a page table;
// 2. map one virtual page to one physical page, allocating any missing tables
//    on the way down, and rejecting duplicate and invalid mappings;
// 3. map a contiguous range of virtual pages to contiguous physical pages;
// 4. walk a page table to find the last-level descriptor for a virtual
//    address; and
// 5. translate a virtual address into a physical address.

// Copies n bytes from kernel memory at src to virtual address va in the
// address space of the page table `pagetable`, which does not have to be active.
//
// returns: 0 on success, or -1 if a page of [va, va + n) is not mapped in
// pagetable (in which case the bytes before that page may have been copied).
int copy_to_address_space(pagetable_t pagetable, uint64 va, const void* src,
                          uint64 n);

// Frees a page table and everything it owns: for user-half mappings both the
// tables and the mapped frames, for kernel-half mappings only the per-process
// table pages (the frames there are shared kernel/device RAM). Safe on nullptr.
void pagetable_destroy(pagetable_t l4);

#endif  // _MMU_MAP_H
