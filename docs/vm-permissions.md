# Virtual memory permissions

For each region: what access EL1 gets, what access EL0 gets, and the memory type.

| Region | EL1 | EL0 | Memory type |
|---|---|---|---|
| Kernel code | `r-x` | `---` | Normal |
| Kernel read-only data, and the embedded user programs | `r--` | `---` | Normal |
| Kernel data and bss, the initial kernel stack, the kernel stacks | `rw-` | `---` | Normal |
| The `kalloc()` pool (which holds every page table) | `rw-` | `---` | Normal |
| The canvases, in the high map | `rw-` | `---` | Normal |
| MMIO addresses and the framebuffer | `rw-` | `---` | Device (MMIO) · Normal (framebuffer) |
| User process code and read-only data | `r--` | `r-x` | Normal |
| User process data and bss | `rw-` | `rw-` | Normal |
| The user process's stack | `rw-` | `rw-` | Normal |
| The user process's canvas, at `USER_CANVAS_BASE` | `rw-` | `rw-` | Normal |
| The page below the user process stack, and everything below `USER_MIN_VA` | `---` | `---` | unmapped |
