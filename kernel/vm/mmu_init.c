#include "mmu_init.h"
#include "memlayout.h"
#include "limits.h"
#include "mmu_regs.h"
#include "printf.h"
#include "vm/mmu_switch.h"
#include "drivers/fb.h"
#include "aarch64.h"    // SCTLR_D_CACHE_ENABLED, SCTLR_I_CACHE_ENABLED

pagetable_t kernel_pagetable;
int mmu_map_kernel(pagetable_t pagetable){
    // INITIAL_KERNEL_STACK is the TOP of the initial stack, which grows down,
    // so its region is [INITIAL_KERNEL_STACK - KSTACK_SIZE, INITIAL_KERNEL_STACK).
    uint64 init_stack = INITIAL_KERNEL_STACK - KSTACK_SIZE;
    struct fb_info* fb = fb_get();

    const struct { uint64 va, pa, size, attr; } regions[] = {
        // lower map: MMIO is Device memory
        { PERIPHERALS_BASE, PERIPHERALS_BASE,
          PERIPHERALS_LIMIT - PERIPHERALS_BASE + 1, DESC_DEV_PAGE_ATTR },
        { ARM_LOCAL_PERIPHERALS_BASE, ARM_LOCAL_PERIPHERALS_BASE,
          ARM_LOCAL_PERIPHERALS_LIMIT - ARM_LOCAL_PERIPHERALS_BASE + 1, DESC_DEV_PAGE_ATTR },
        // higher map
        { KERNEL_PHYS_TO_VIRT(init_stack), init_stack, KSTACK_SIZE, DESC_KERN_DATA_PAGE_ATTR },
        { KERNEL_PHYS_TO_VIRT(KALLOC_BASE), KALLOC_BASE,
          KALLOC_LIMIT - KALLOC_BASE, DESC_KERN_DATA_PAGE_ATTR },
        // kernel image, split on the linker's page-aligned section boundaries
        { (uint64)kernel_begin, KERNEL_VIRT_TO_PHYS(kernel_begin),
          (uint64)(text_end - kernel_begin), DESC_KERN_CODE_PAGE_ATTR },
        { (uint64)text_end, KERNEL_VIRT_TO_PHYS(text_end),
          (uint64)(rodata_end - text_end), DESC_KERN_RODATA_PAGE_ATTR },
        { (uint64)rodata_end, KERNEL_VIRT_TO_PHYS(rodata_end),
          (uint64)(elf_executables_begin - rodata_end), DESC_KERN_DATA_PAGE_ATTR },
        { (uint64)elf_executables_begin, KERNEL_VIRT_TO_PHYS(elf_executables_begin),
          (uint64)(kernel_image_end - elf_executables_begin), DESC_KERN_RODATA_PAGE_ATTR },
        { KERNEL_PHYS_TO_VIRT(KSTACKS_BASE), KSTACKS_BASE,
          NPROC * KSTACK_SIZE, DESC_KERN_DATA_PAGE_ATTR },
        { (uint64)fb->pixels, KERNEL_VIRT_TO_PHYS(fb->pixels),
          (uint64)fb->pitch * FB_HEIGHT * 2, DESC_DEV_PAGE_ATTR },  // TEMP: Device, for Part B row-2 measurement (revert to DESC_FB_PAGE_ATTR): Normal memory
        { KERNEL_PHYS_TO_VIRT(CANVASES_BASE), CANVASES_BASE, CANVAS_SIZE * NPROC, DESC_KERN_DATA_PAGE_ATTR }
    };
    for (uint64 i = 0; i < sizeof(regions) / sizeof(regions[0]); i++) {
        int r = pagetable_add_range_mapping(pagetable, regions[i].va, regions[i].pa,
                                            regions[i].size, regions[i].attr);
        if (r != 0) return r;
    }
    return 0;
}

void mmu_init(void){
    kernel_pagetable = pagetable_create();
    if (!kernel_pagetable) panic("mmu_init: out of memory for kernel_pagetable");
    if (mmu_map_kernel(kernel_pagetable) < 0) panic("mmu_init: mapping the kernel failed");
    mmu_switch_pagetable(mmu_ptr_to_pa(kernel_pagetable));

    // Now that the kernel runs on kernel_pagetable, turn the caches on.
    uint64 sctlr;
    asm volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    sctlr |= SCTLR_D_CACHE_ENABLED | SCTLR_I_CACHE_ENABLED;
    asm volatile("msr sctlr_el1, %0" :: "r"(sctlr));
    asm volatile("isb");   // later instructions run with the caches on
}