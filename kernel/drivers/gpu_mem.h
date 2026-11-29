#ifndef _DRIVERS_GPU_MEM_H
#define _DRIVERS_GPU_MEM_H

// GPU-coherent memory via the VideoCore mailbox.
//
// The V3D reads control lists and textures through the VideoCore bus, not the
// ARM cached view, so those buffers must come from the GPU's own allocator, not
// kalloc(). The firmware hands back a handle (allocate) and, once locked, a bus
// address the GPU can use. kalloc'd RAM would read stale through the cache and
// give silent corruption.

#include "types.h"

struct gpu_mem {
  uint32 handle;    // firmware handle, for unlock/release
  uint32 bus_addr;  // GPU bus address: what you write into control-list registers
};

// Allocate + lock `size` bytes (aligned to `align`) with the given MEM_FLAG_*.
// Returns {0,0} on failure. Flags are typically MEM_FLAG_GPU.
struct gpu_mem gpu_mem_alloc(uint32 size, uint32 align, uint32 flags);

// Unlock + release a buffer from gpu_mem_alloc().
void gpu_mem_free(struct gpu_mem m);

#endif  // _DRIVERS_GPU_MEM_H
