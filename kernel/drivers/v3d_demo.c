#include "v3d.h"
#include "fb.h"
#include "printf.h"

// On-screen evidence for the grading server's framebuffer capture. The demo
// draws into the top (visible) half of the framebuffer and then holds forever,
// so whatever it paints is what a screenshot shows. Serial carries the same
// verdict for a no-framebuffer run.

#define BAR_H 80   // height of the Stage 1 status bar, in pixels

// Solid rectangle into the CPU view of the framebuffer. Pixel order is RGB
// (fb.c SET_PIX_ORDER=1): 0xFF00FF00 green, 0xFF0000FF red, like the compositor.
static void fill(struct fb_info* fb, uint32 x, uint32 y,
                 uint32 w, uint32 h, uint32 color) {
  for (uint32 j = 0; j < h; j++) {
    uint32* row = fb->pixels + (y + j) * fb->pitch_w + x;
    for (uint32 i = 0; i < w; i++) row[i] = color;
  }
}

void v3d_demo(void) {
  struct fb_info* fb = fb_get();
  int alive = v3d_init();   // power up + IDENT0, prints the serial verdict

  // Stage 1: a bar across the top -- green if the V3D is alive, red if not.
  if (fb->pixels) {
    fill(fb, 0, 0, fb->width, BAR_H, alive ? 0xFF00FF00u : 0xFF0000FFu);
    asm volatile("dsb sy" ::: "memory");   // push the stores to RAM for scanout
  }
  printf("v3d: demo stage 1 -- %s bar painted; holding.\r\n",
         alive ? "GREEN (V3D alive)" : "RED (no V3D)");

  for (;;) asm volatile("wfe");
}
