#include "v3d.h"
#include "utils.h"
#include "mbox.h"
#include "printf.h"

uint32 v3d_rd(uint32 off) { return mmio_read32(V3D(off)); }
void   v3d_wr(uint32 off, uint32 val) { mmio_write32(V3D(off), val); }

uint32 v3d_ident0(void) { return v3d_rd(V3D_IDENT0); }

int v3d_init(void) {
  // Enabling the QPU powers the V3D domain, so its registers read back.
  static volatile uint32 __attribute__((aligned(64))) m[8];
  m[0] = 8 * 4;
  m[1] = MBOX_REQUEST;
  m[2] = MBOX_TAG_ENABLE_QPU;
  m[3] = 4;
  m[4] = 0;
  m[5] = 1;                 // 1 = enable
  m[6] = MBOX_TAG_LAST;
  int ok = mbox_call(m);

  uint32 id = v3d_ident0();
  int alive = (id == V3D_IDENT0_MAGIC);
  printf("v3d: ENABLE_QPU %s, IDENT0=0x%08x (%s)\r\n",
         ok ? "ok" : "FAILED", id, alive ? "alive" : "dead -- no V3D here");
  return alive;
}
