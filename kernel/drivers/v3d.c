#include "v3d.h"
#include "utils.h"

uint32 v3d_rd(uint32 off) { return mmio_read32(V3D(off)); }
void   v3d_wr(uint32 off, uint32 val) { mmio_write32(V3D(off), val); }

uint32 v3d_ident0(void) { return v3d_rd(V3D_IDENT0); }
