#ifndef _DRIVERS_V3D_H
#define _DRIVERS_V3D_H

// VideoCore IV "V3D" 3D unit on the Raspberry Pi 3B (BCM2837).
//
// The V3D register block lives at bus 0x7EC00000, which the SoC maps to ARM
// physical 0x3FC00000 -- inside the peripheral window (PERIPHERALS_BASE..LIMIT),
// so it is already device-mapped and reached like any other MMIO register.
//
// The V3D is a tile-based renderer: the CPU builds *control lists* in memory and
// hands the GPU their bus addresses; the GPU walks them to bin geometry and then
// render tiles. Register offsets are from the VideoCore IV 3D Architecture
// Reference Guide. QEMU does not emulate the V3D, so none of this is meaningful
// under emulation -- v3d_init() reports that by reading back a dead IDENT0.

#include "types.h"

#define V3D_BASE   0x3FC00000u
#define V3D(off)   ((uint64)V3D_BASE + (uint64)(off))   // 64-bit: avoids int->ptr cast

// Identity / version. IDENT0 reads 0x02443356 ("V3D" + rev) when powered.
#define V3D_IDENT0   0x000
#define V3D_IDENT1   0x004
#define V3D_IDENT2   0x008

// Caches.
#define V3D_SCRATCH  0x010
#define V3D_L2CACTL  0x020   // L2 cache control
#define V3D_SLCACTL  0x024   // slices (L1 T/uniforms/instr) cache control

// Interrupts.
#define V3D_INTCTL   0x030
#define V3D_INTENA   0x034
#define V3D_INTDIS   0x038

// Control-list executor: thread 0 = binning, thread 1 = rendering.
#define V3D_CT0CS    0x100   // control & status
#define V3D_CT1CS    0x104
#define V3D_CT0EA    0x108   // end address (bus addr just past the list)
#define V3D_CT1EA    0x10c
#define V3D_CT0CA    0x110   // current address (write the list's start here to kick)
#define V3D_CT1CA    0x114
#define V3D_CT0LC    0x120   // list counter
#define V3D_CT1LC    0x124
#define V3D_CT0PC    0x128   // primitive list counter
#define V3D_CT1PC    0x12c

// Pipeline status and the two completion counters we poll on.
#define V3D_PCS      0x130   // pipeline control & status
#define V3D_BFC      0x134   // binning mode flush count  (advances when binning done)
#define V3D_RFC      0x138   // rendering mode frame count (advances when render done)

// Binner memory pool (overspill) -- the GPU asks for more tile memory here.
#define V3D_BPCA     0x300   // current address of binning memory pool
#define V3D_BPCS     0x304   // remaining size of binning memory pool
#define V3D_BPOA     0x308   // address of overspill block
#define V3D_BPOS     0x30c   // size of overspill block

// QPU scheduler / user-program request (for running fragment shaders directly).
#define V3D_SQRSV0   0x410
#define V3D_SQRSV1   0x414
#define V3D_SQCNTL   0x418
#define V3D_SRQPC    0x430   // program counter: writing it queues a QPU program
#define V3D_SRQUA    0x434   // uniforms address
#define V3D_SRQUL    0x438   // uniforms length
#define V3D_SRQCS    0x43c   // control & status (completed-program count in bits)

// Raw register access (physical == virtual in the device map).
uint32 v3d_rd(uint32 off);
void   v3d_wr(uint32 off, uint32 val);

// Read V3D_IDENT0. Returns 0x02443356 when the V3D is powered and alive.
uint32 v3d_ident0(void);

// The IDENT0 value a live VideoCore IV V3D reports ("V3D" + revision nibble).
#define V3D_IDENT0_MAGIC 0x02443356u

// Power up the V3D (mailbox ENABLE_QPU), read IDENT0, print the verdict over
// serial. Returns 1 if the V3D is alive (IDENT0 == magic), 0 otherwise. Safe to
// call under QEMU: it simply reports "not alive" there.
int v3d_init(void);

// GPU demo entry (kernel/drivers/v3d_demo.c). Built always, entered only when
// the kernel is compiled with GPU_DEMO=1. Draws evidence to the framebuffer and
// serial, then loops forever -- it never returns.
void v3d_demo(void);

#endif  // _DRIVERS_V3D_H
