#include "gpu_mem.h"
#include "mbox.h"

// One 64-byte-aligned message buffer (owns its cache lines), reused per call.
static volatile uint32 __attribute__((aligned(64))) buf[16];

struct gpu_mem gpu_mem_alloc(uint32 size, uint32 align, uint32 flags) {
  struct gpu_mem m = {0, 0};

  // ALLOCATE_MEMORY: [size, align, flags] -> [handle].
  buf[0] = 9 * 4;
  buf[1] = MBOX_REQUEST;
  buf[2] = MBOX_TAG_ALLOC_MEMORY;
  buf[3] = 12;            // value buffer bytes (3 words in, 1 out)
  buf[4] = 0;
  buf[5] = size;
  buf[6] = align;
  buf[7] = flags;
  buf[8] = MBOX_TAG_LAST;
  if (!mbox_call(buf) || buf[5] == 0) return m;
  m.handle = buf[5];

  // LOCK_MEMORY: [handle] -> [bus address].
  buf[0] = 8 * 4;
  buf[1] = MBOX_REQUEST;
  buf[2] = MBOX_TAG_LOCK_MEMORY;
  buf[3] = 4;
  buf[4] = 0;
  buf[5] = m.handle;
  buf[6] = MBOX_TAG_LAST;
  if (!mbox_call(buf)) { gpu_mem_free(m); m.handle = 0; return m; }
  m.bus_addr = buf[5];
  return m;
}

void gpu_mem_free(struct gpu_mem m) {
  if (m.handle == 0) return;

  // UNLOCK_MEMORY: [handle].
  buf[0] = 8 * 4;
  buf[1] = MBOX_REQUEST;
  buf[2] = MBOX_TAG_UNLOCK_MEMORY;
  buf[3] = 4;
  buf[4] = 0;
  buf[5] = m.handle;
  buf[6] = MBOX_TAG_LAST;
  mbox_call(buf);

  // RELEASE_MEMORY: [handle].
  buf[0] = 8 * 4;
  buf[1] = MBOX_REQUEST;
  buf[2] = MBOX_TAG_RELEASE_MEMORY;
  buf[3] = 4;
  buf[4] = 0;
  buf[5] = m.handle;
  buf[6] = MBOX_TAG_LAST;
  mbox_call(buf);
}
