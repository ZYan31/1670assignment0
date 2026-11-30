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
// Stage 2.5: draw one rectangle with the CPU and an *identical* one with the
// V3D, side by side. Unlike the earlier clear-color version (whole 64x64 tiles),
// the GPU rectangle is now a real rasterized quad (two triangles) pushed through
// the full binning + rendering pipeline with a fragment shader -- so it can land
// on arbitrary pixels and exactly match the CPU rectangle's size and position.
// This is the same pipeline the compositor (Stage 3) will use, with a
// solid-color shader standing in for the texture-sampling one.
//
// The recipe (control-list opcodes, NV shader-state record, NV vertex format,
// and the fill-color QPU shader) follows PeterLemon's known-working bare-metal
// VideoCore IV demo (RaspberryPi/V3D/ControlList/NV/Vertex_Array/Triangle_Strip/
// FillColor). Addressing: every V3D-visible pointer is an ARM-physical address
// (bus & 0x3FFFFFFF), matching Stage 2.
//
// Because the render pass clears and stores the whole framebuffer, we render the
// GPU rect FIRST (white background + blue quad on the right), then let the CPU
// paint the status bar and the left blue rect over it.

// Pixel format (fb.c sets pixel order RGB): the u32 is 0xAABBGGRR in memory, so
// red=0xFF0000FF, green=0xFF00FF00, blue=0xFFFF0000, white=0xFFFFFFFF. The GPU
// fragment shader loads this same u32 straight into the tile buffer, so if the
// GPU rect comes out a different color only RGBA_BLUE below changes.
#define RGBA_GREEN 0xFF00FF00u
#define RGBA_RED   0xFF0000FFu
#define RGBA_BLUE  0xFFFF0000u
#define RGBA_WHITE 0xFFFFFFFFu

#define F32_ONE    0x3F800000u   // 1.0f bit pattern (vertex Z and 1/W)

// Control-list record opcodes (VideoCore IV).
#define OP_FLUSH             0x04
#define OP_START_BINNING     0x06
#define OP_BRANCH_SUBLIST    0x11
#define OP_STORE_MS          0x18   // store multisample tile
#define OP_STORE_MS_END      0x19   // ... last tile: also ends the frame
#define OP_STORE_GENERAL     0x1C   // store tile buffer general (Store_None primes)
#define OP_VERTEX_ARRAY_PRIM 0x21
#define OP_NV_SHADER_STATE   0x41
#define OP_CONFIG_BITS       0x60
#define OP_CLIP_WINDOW       0x66
#define OP_VIEWPORT_OFFSET   0x67
#define OP_TILE_BIN_CONFIG   0x70
#define OP_RENDER_CONFIG     0x71
#define OP_CLEAR_COLORS      0x72
#define OP_TILE_COORDS       0x73

#define PRIM_TRIANGLE_STRIP  0x05
#define RENDER_RGBA8888      0x0004 // 0x71 flags: 32bpp RGBA8888, linear
#define BIN_AUTO_INIT_STATE  0x04   // 0x70 flags: auto-initialise tile state array

#define TILE 64
#define MAX_COLS 10
#define MAX_ROWS 8
#define MAX_TILES (MAX_COLS * MAX_ROWS)

// Buffers the V3D reads/writes, all in regular kernel RAM, handed to the GPU by
// physical address. The control lists, shader, vertex data and NV record are
// CPU-written / GPU-read (clean the dcache after writing). The tile allocation
// and tile state arrays are GPU-written during binning and GPU-read during
// rendering (clean once so no stale CPU lines evict over them).
static volatile uint8  __attribute__((aligned(64)))  g_bin_clist[256];
static volatile uint8  __attribute__((aligned(64)))  g_render_clist[2048];
static volatile uint8  __attribute__((aligned(16)))  g_nv_record[16];
static volatile uint8  __attribute__((aligned(16)))  g_vertex[64];      // 4 verts * 12B
static volatile uint32 __attribute__((aligned(16)))  g_shader[12];      // fill-color QPU
static volatile uint8  __attribute__((aligned(256))) g_tile_alloc[8192];
static volatile uint8  __attribute__((aligned(16)))  g_tile_state[48 * MAX_TILES];

// Fill-color fragment shader (6 QPU instructions = 12 little-endian words).
// g_shader[2] is the ldi immediate = the output color, set per draw.
static const uint32 shader_fill_color[12] = {
  0x009E7000, 0x100009E7,   // nop ; nop ; nop
  0x00000000, 0xE0020BA7,   // ldi tlbc, <color>   (<-- word [2] overwritten)
  0x009E7000, 0x500009E7,   // nop ; nop ; sbdone
  0x009E7000, 0x300009E7,   // nop ; nop ; thrend
  0x009E7000, 0x100009E7,   // nop ; nop ; nop  (delay slot)
  0x009E7000, 0x100009E7,   // nop ; nop ; nop  (delay slot)
};

// Solid-color rectangle into the CPU view of the framebuffer.
static void fill(struct fb_info* fb, uint32 x, uint32 y,
                 uint32 w, uint32 h, uint32 color) {
  for (uint32 j = 0; j < h; j++) {
    uint32* row = fb->pixels + (y + j) * fb->pitch_w + x;
    for (uint32 i = 0; i < w; i++) row[i] = color;
  }
}

// Little-endian append helpers for the control lists.
static uint8* put8 (uint8* p, uint8  v) { *p++ = v; return p; }
static uint8* put16(uint8* p, uint16 v) { *p++ = v & 0xff; *p++ = (v >> 8) & 0xff; return p; }
static uint8* put32(uint8* p, uint32 v) {
  for (int i = 0; i < 4; i++) { *p++ = v & 0xff; v >>= 8; }
  return p;
}

// ARM-physical address of a kernel pointer, masked to the V3D address space.
static uint32 pa32(const volatile void* p) {
  return (uint32)(mmu_ptr_to_pa((uint64*)p) & 0x3FFFFFFFu);
}

// Rasterize a solid-color rectangle (rx,ry,rw,rh) into the framebuffer at
// fb_phys via the full V3D pipeline. The render pass clears the whole fb_w x fb_h
// framebuffer to white and draws the quad, storing every tile. Returns 1 if both
// the binning (BFC) and rendering (RFC) stages completed, 0 on timeout.
static int v3d_draw_rect_gpu(uint32 fb_phys, uint32 fb_w, uint32 fb_h,
                             uint32 rx, uint32 ry, uint32 rw, uint32 rh,
                             uint32 color) {
  uint32 cols = (fb_w + TILE - 1) / TILE;
  uint32 rows = (fb_h + TILE - 1) / TILE;

  // Fragment shader: fill-color program with the immediate set to our color.
  for (int i = 0; i < 12; i++) g_shader[i] = shader_fill_color[i];
  g_shader[2] = color;

  // Vertex data: triangle strip TL, BL, TR, BR of the rectangle. Screen pixel
  // coordinates in 12.4 fixed point (value = pixels * 16), top-left origin.
  uint32 x0 = rx, x1 = rx + rw, y0 = ry, y1 = ry + rh;
  const uint32 vx[4] = { x0, x0, x1, x1 };
  const uint32 vy[4] = { y0, y1, y0, y1 };
  uint8* v = (uint8*)g_vertex;
  for (int i = 0; i < 4; i++) {
    v = put16(v, (uint16)(vx[i] * 16));  // X (12.4)
    v = put16(v, (uint16)(vy[i] * 16));  // Y (12.4)
    v = put32(v, F32_ONE);               // Z
    v = put32(v, F32_ONE);               // 1/W
  }

  // NV shader-state record (16 bytes, 16-byte aligned).
  uint8* n = (uint8*)g_nv_record;
  n = put8(n, 0);               // flags: single-threaded fragment shader
  n = put8(n, 3 * 4);           // shaded vertex data stride (12 bytes/vertex)
  n = put8(n, 0);               // fragment shader # uniforms
  n = put8(n, 0);               // fragment shader # varyings
  n = put32(n, pa32(g_shader)); // fragment shader code address
  n = put32(n, 0);              // fragment shader uniforms address
  n = put32(n, pa32(g_vertex)); // shaded vertex data address

  uint32 bin_alloc_pa = pa32(g_tile_alloc);
  uint32 bin_state_pa = pa32(g_tile_state);

  // --- Binning control list (thread 0) ---
  uint8* b = (uint8*)g_bin_clist;
  b = put8(b, OP_TILE_BIN_CONFIG);
  b = put32(b, bin_alloc_pa);
  b = put32(b, sizeof(g_tile_alloc));
  b = put32(b, bin_state_pa);
  b = put8(b, (uint8)cols);
  b = put8(b, (uint8)rows);
  b = put8(b, BIN_AUTO_INIT_STATE);
  b = put8(b, OP_START_BINNING);
  b = put8(b, OP_CLIP_WINDOW);
  b = put16(b, 0); b = put16(b, 0); b = put16(b, (uint16)fb_w); b = put16(b, (uint16)fb_h);
  b = put8(b, OP_CONFIG_BITS);
  b = put8(b, 0x03);            // enable forward + reverse facing primitives
  b = put16(b, 0x0200);         // early-Z updates enable
  b = put8(b, OP_VIEWPORT_OFFSET);
  b = put16(b, 0); b = put16(b, 0);
  b = put8(b, OP_NV_SHADER_STATE);
  b = put32(b, pa32(g_nv_record));
  b = put8(b, OP_VERTEX_ARRAY_PRIM);
  b = put8(b, PRIM_TRIANGLE_STRIP);
  b = put32(b, 4);              // vertex count
  b = put32(b, 0);              // first vertex index
  b = put8(b, OP_FLUSH);
  uint32 bin_len = (uint32)(b - (uint8*)g_bin_clist);

  // --- Rendering control list (thread 1) ---
  uint8* r = (uint8*)g_render_clist;
  r = put8(r, OP_CLEAR_COLORS);
  r = put32(r, RGBA_WHITE); r = put32(r, RGBA_WHITE);  // clear color (2x RGBA8888)
  r = put32(r, 0);                                     // clear VG mask / ZS
  r = put8(r, 0);                                      // clear stencil
  r = put8(r, OP_RENDER_CONFIG);
  r = put32(r, fb_phys);
  r = put16(r, (uint16)fb_w); r = put16(r, (uint16)fb_h);
  r = put16(r, RENDER_RGBA8888);
  // Prime the tile buffer: Store_None at (0,0).
  r = put8(r, OP_TILE_COORDS); r = put8(r, 0); r = put8(r, 0);
  r = put8(r, OP_STORE_GENERAL); r = put16(r, 0x0000); r = put32(r, 0);
  // Every tile: set coords, branch into its binned sub-list, store. Last tile
  // ends the frame.
  for (uint32 row = 0; row < rows; row++) {
    for (uint32 col = 0; col < cols; col++) {
      int last = (row == rows - 1) && (col == cols - 1);
      r = put8(r, OP_TILE_COORDS); r = put8(r, (uint8)col); r = put8(r, (uint8)row);
      r = put8(r, OP_BRANCH_SUBLIST);
      r = put32(r, bin_alloc_pa + (row * cols + col) * 32);
      r = put8(r, last ? OP_STORE_MS_END : OP_STORE_MS);
    }
  }
  uint32 render_len = (uint32)(r - (uint8*)g_render_clist);

  // Push everything the GPU reads to RAM; evict stale lines over the GPU-written
  // binning scratch.
  dcache_clean_poc(g_shader, sizeof(g_shader));
  dcache_clean_poc(g_vertex, sizeof(g_vertex));
  dcache_clean_poc(g_nv_record, sizeof(g_nv_record));
  dcache_clean_poc(g_bin_clist, bin_len);
  dcache_clean_poc(g_render_clist, render_len);
  dcache_clean_poc(g_tile_alloc, sizeof(g_tile_alloc));
  dcache_clean_poc(g_tile_state, sizeof(g_tile_state));

  uint32 bin_pa    = pa32(g_bin_clist);
  uint32 render_pa = pa32(g_render_clist);
  printf("v3d: bin  list len=%u phys=0x%08x alloc=0x%08x state=0x%08x tiles=%ux%u\r\n",
         bin_len, bin_pa, bin_alloc_pa, bin_state_pa, cols, rows);
  printf("v3d: rndr list len=%u phys=0x%08x fb=0x%08x rect=(%u,%u %ux%u)\r\n",
         render_len, render_pa, fb_phys, rx, ry, rw, rh);

  // Kick binning (thread 0): wait for the flush count to advance.
  uint32 bfc0 = v3d_rd(V3D_BFC) & 0xff;
  v3d_wr(V3D_CT0CA, bin_pa);
  v3d_wr(V3D_CT0EA, bin_pa + bin_len);
  int bin_done = 0;
  for (uint32 i = 0; i < 4000000u; i++) {
    if ((v3d_rd(V3D_BFC) & 0xff) != bfc0) { bin_done = 1; break; }
  }
  printf("v3d: bin  %s BFC=%u CT0CS=0x%08x CT0CA=0x%08x\r\n",
         bin_done ? "DONE" : "TIMEOUT", v3d_rd(V3D_BFC) & 0xff,
         v3d_rd(V3D_CT0CS), v3d_rd(V3D_CT0CA));

  // Kick rendering (thread 1): wait for the frame count to advance.
  uint32 rfc0 = v3d_rd(V3D_RFC) & 0xff;
  v3d_wr(V3D_CT1CA, render_pa);
  v3d_wr(V3D_CT1EA, render_pa + render_len);
  int render_done = 0;
  for (uint32 i = 0; i < 4000000u; i++) {
    if ((v3d_rd(V3D_RFC) & 0xff) != rfc0) { render_done = 1; break; }
  }
  printf("v3d: rndr %s RFC=%u CT1CS=0x%08x CT1CA=0x%08x\r\n",
         render_done ? "DONE" : "TIMEOUT", v3d_rd(V3D_RFC) & 0xff,
         v3d_rd(V3D_CT1CS), v3d_rd(V3D_CT1CA));

  asm volatile("dsb sy" ::: "memory");
  return bin_done && render_done;
}

void v3d_demo(void) {
  struct fb_info* fb = fb_get();
  int alive = v3d_init();   // clock + QPU power-up + IDENT0, prints verdict

  if (!fb->pixels) { printf("v3d: no framebuffer\r\n"); for (;;) asm volatile("wfe"); }

  // GPU rectangle FIRST: the render pass repaints the whole framebuffer (white
  // background + blue quad on the right). Then the CPU draws over it, so both
  // rectangles survive. The GPU rect matches the CPU rect's size and y exactly,
  // mirrored to the right half.
  int ok = 0;
  if (alive) {
    uint32 fb_phys = fb->bus_addr & 0x3FFFFFFFu;
    ok = v3d_draw_rect_gpu(fb_phys, fb->width, fb->height, 384, 160, 192, 128, RGBA_BLUE);
    printf("v3d: GPU rect %s\r\n", ok ? "rendered" : "FAILED (timeout)");
  } else {
    printf("v3d: GPU rect skipped (V3D not alive)\r\n");
  }

  // CPU side, painted over the GPU's output.
  fill(fb, 0, 0, fb->width, 48, alive ? RGBA_GREEN : RGBA_RED);  // status bar
  fill(fb, 64, 160, 192, 128, RGBA_BLUE);                        // CPU rect, left

  asm volatile("dsb sy" ::: "memory");
  printf("v3d: demo -- CPU rect (left) + GPU rect (right), identical; holding.\r\n");
  for (;;) asm volatile("wfe");
}
