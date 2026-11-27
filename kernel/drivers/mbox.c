#include "drivers/mbox.h"
#include "vm/mmu_macros.h"
#include "types.h"
#include "utils.h"
#include "vm/cache.h"   // dcache_clean_poc(), dcache_inval_poc()

// Send one property-channel message to the GPU and wait for the reply.
//
// This is a polling driver, like your Project 1 UART: there is no interrupt
// involved and we simply spin until the hardware is ready. That is fine here
// because mailbox calls are rare (a handful at boot, and one per frame in
// Quest 5) and the GPU answers quickly.
int mbox_call(volatile uint32* buf) {
  // Build the message word: the buffer's address in the top 28 bits, the
  // channel number in the bottom 4. This is why the buffer has to be 16-byte
  // aligned -- otherwise its low bits would collide with the channel.
  // The GPU knows nothing about our page tables: it needs the buffer's
  // *physical* address, not the (high) virtual address that buf holds.
  uint64 pa = mmu_ptr_to_pa((uint64*)(uint64)buf);
  uint32 msg = ((uint32)pa & ~0xFu) | (MBOX_CH_PROP & 0xFu);

  // Push the request out of the cache so the GPU reads what we wrote, not stale
  // RAM. buf[0] is the message's total size in bytes.
  dcache_clean_poc((void*)(uint64)buf, buf[0]);

  // Wait until the GPU has room for a request.
  while (mmio_read32(MBOX_STATUS) & MBOX_FULL) {
    __asm__ volatile("nop");
  }

  mmio_write32(MBOX_WRITE, msg);

  // Wait for *our* reply. The mailbox is shared between channels, so a read
  // can return somebody else's message; the reply we want is the one whose
  // word matches the one we sent.
  while (1) {
    while (mmio_read32(MBOX_STATUS) & MBOX_EMPTY) {
      __asm__ volatile("nop");
    }
    if (mmio_read32(MBOX_READ) == msg) {
      // The GPU has written its answers back into our buffer in place, and
      // put a status code in buf[1]. Drop the stale cache lines so we read the
      // GPU's reply from RAM, not our pre-call copy.
      dcache_inval_poc((void*)(uint64)buf, buf[0]);
      return buf[1] == MBOX_SUCCESS;
    }
  }
}
