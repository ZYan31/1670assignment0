#include "v3d.h"
#include "fb.h"
#include "printf.h"
#include "utils.h"
#include "vm/cache.h"        // dcache_clean_poc
#include "vm/mmu_macros.h"   // mmu_ptr_to_pa

// On-screen evidence for the grading server's framebuffer capture, plus the same
// facts on serial. The demo draws into the top (visible) half of the framebuffer
// and holds forever, so a screenshot shows the final state.
//
// Stage 2: draw one rectangle with the CPU and an identical one with the V3D,
// side by side. The CPU rect is a plain memcpy-style fill; the GPU rect is a
// "clear color" render -- the V3D fills a block of 64x64 tiles with a solid
// color and stores them to the framebuffer, driven by a control list we build in
// RAM. No shaders, no geometry: the minimal proof that the GPU writes pixels.
//
// Addressing: the V3D reads the control list and writes the framebuffer by
// ARM-physical address (bus & 0x3FFFFFFF), the convention the one reference clear
// demo that actually runs (PeterLemon) uses. We never hand the V3D a high bus
// alias.

// Pixel format (fb.c sets pixel order RGB): the u32 is 0xAABBGGRR in memory, so
// red=0xFF0000FF, green=0xFF00FF00, blue=0xFFFF0000. The CPU writes these u32s
// directly; we hand the V3D the same u32 as its clear color and see on hardware
// whether its channel order matches (if the GPU rect comes out a different
// color, only this constant changes).
#define RGBA_GREEN 0xFF00FF00u
#define RGBA_RED   0xFF0000FFu
#define RGBA_BLUE  0xFFFF0000u

#define TILE 64            // V3D tile size in pixels (64x64)

// Control-list record opcodes (VideoCore IV).
#define OP_STORE_GENERAL 0x1C   // store tile buffer general (Store_None clears it)
#define OP_STORE_MS      0x18   // store multisample (write one tile to memory)
#define OP_STORE_MS_END  0x19   // ... last tile: also ends the frame
#define OP_RENDER_CFG    0x71   // tile rendering mode configuration
#define OP_CLEAR_COLORS  0x72   // clear colors
#define OP_TILE_COORDS   0x73   // tile coordinates

#define RENDER_RGBA8888  0x0004 // 0x71 flags: 32bpp RGBA8888, no MS, linear

// Control list, in regular kernel RAM; the V3D reads it by physical address.
static volatile uint8 __attribute__((aligned(64))) g_clist[2048];

// Solid-color rectangle into the CPU view of the framebuffer.
static void fill(struct fb_info* fb, uint32 x, uint32 y,
                 uint32 w, uint32 h, uint32 color) {
  for (uint32 j = 0; j < h; j++) {
    uint32* row = fb->pixels + (y + j) * fb->pitch_w + x;
    for (uint32 i = 0; i < w; i++) row[i] = color;
  }
}

// Little-endian append helpers for the control list.
static uint8* put8 (uint8* p, uint8  v) { *p++ = v; return p; }
static uint8* put16(uint8* p, uint16 v) { *p++ = v & 0xff; *p++ = (v >> 8) & 0xff; return p; }
static uint8* put32(uint8* p, uint32 v) {
  for (int i = 0; i < 4; i++) { *p++ = v & 0xff; v >>= 8; }
  return p;
}

// Fill tile columns [col0,col1) x rows [row0,row1) of a w x h framebuffer at
// physical address fb_phys with a solid color, using the V3D render pipeline.
// Returns 1 if the render completed (RFC advanced), 0 on timeout.
static int v3d_fill_tiles(uint32 fb_phys, uint32 w, uint32 h, uint32 color,
                          uint32 col0, uint32 col1, uint32 row0, uint32 row1) {
  uint8* p = (uint8*)g_clist;

  // Clear Colors: the color the tile buffer is cleared to (repeated for the
  // 64-bit tile write), then VG mask and stencil.
  p = put8(p, OP_CLEAR_COLORS);
  p = put32(p, color);
  p = put32(p, color);
  p = put32(p, 0);
  p = put8(p, 0);

  // Tile Rendering Mode Config: where/how to store tiles.
  p = put8(p, OP_RENDER_CFG);
  p = put32(p, fb_phys);
  p = put16(p, (uint16)w);
  p = put16(p, (uint16)h);
  p = put16(p, RENDER_RGBA8888);

  // Initial clear: a Store_None at tile (0,0) loads the clear color into the
  // tile buffer without writing memory.
  p = put8(p, OP_TILE_COORDS); p = put8(p, 0); p = put8(p, 0);
  p = put8(p, OP_STORE_GENERAL); p = put16(p, 0x0000); p = put32(p, 0);

  // Store each selected tile; the last one ends the frame.
  for (uint32 row = row0; row < row1; row++) {
    for (uint32 col = col0; col < col1; col++) {
      int last = (row == row1 - 1) && (col == col1 - 1);
      p = put8(p, OP_TILE_COORDS); p = put8(p, (uint8)col); p = put8(p, (uint8)row);
      p = put8(p, last ? OP_STORE_MS_END : OP_STORE_MS);
    }
  }

  uint32 len = (uint32)(p - (uint8*)g_clist);
  uint32 clist_phys = (uint32)mmu_ptr_to_pa((uint64*)g_clist);
  dcache_clean_poc(g_clist, len);   // push the list to RAM for the V3D

  uint32 rfc0 = v3d_rd(V3D_RFC) & 0xff;
  printf("v3d: render list len=%u phys=0x%08x fb=0x%08x RFC0=%u cols=%u..%u rows=%u..%u\r\n",
         len, clist_phys, fb_phys, rfc0, col0, col1, row0, row1);

  // Kick render thread 1: current address = list start, end address = one past
  // the list. Writing the end address starts the thread.
  v3d_wr(V3D_CT1CA, clist_phys);
  v3d_wr(V3D_CT1EA, clist_phys + len);

  int done = 0;
  for (uint32 i = 0; i < 4000000u; i++) {
    if ((v3d_rd(V3D_RFC) & 0xff) != rfc0) { done = 1; break; }
  }
  printf("v3d: render %s RFC=%u CT1CS=0x%08x CT1CA=0x%08x\r\n",
         done ? "DONE" : "TIMEOUT", v3d_rd(V3D_RFC) & 0xff,
         v3d_rd(V3D_CT1CS), v3d_rd(V3D_CT1CA));
  asm volatile("dsb sy" ::: "memory");
  return done;
}

void v3d_demo(void) {
  struct fb_info* fb = fb_get();
  int alive = v3d_init();   // clock + QPU power-up + IDENT0, prints verdict

  if (!fb->pixels) { printf("v3d: no framebuffer\r\n"); for (;;) asm volatile("wfe"); }

  // Thin status bar at the very top: green = V3D alive, red = not.
  fill(fb, 0, 0, fb->width, 48, alive ? RGBA_GREEN : RGBA_RED);

  // CPU rectangle, left: a 192x128 blue block at (64,160), the plain fill path.
  fill(fb, 64, 160, 192, 128, RGBA_BLUE);

  // GPU rectangle, right: the V3D clears tile columns 6..8 (x 384..576), rows
  // 3..4 to the same blue. The V3D origin is bottom-left, so rows 3..4 land near
  // the vertical middle -- next to the CPU rect if that assumption holds.
  if (alive) {
    uint32 fb_phys = fb->bus_addr & 0x3FFFFFFFu;
    int ok = v3d_fill_tiles(fb_phys, fb->width, fb->height, RGBA_BLUE, 6, 9, 3, 5);
    printf("v3d: GPU rect %s\r\n", ok ? "rendered" : "FAILED (timeout)");
  } else {
    printf("v3d: GPU rect skipped (V3D not alive)\r\n");
  }

  asm volatile("dsb sy" ::: "memory");
  printf("v3d: demo stage 2 -- CPU rect (left) + GPU rect (right); holding.\r\n");
  for (;;) asm volatile("wfe");
}
