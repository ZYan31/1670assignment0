#include "compositor.h"
#include "console.h"   // foreground_pid: which window has the keyboard focus
#include "debug.h"     // DEBUG()
#include "printf.h"    // printf()

#define COMPOSITOR_SAMPLE 300   // frames averaged before each timing report

// The physical counter and its frequency (Hz), for sub-tick frame timing.
static inline uint64 cntpct(void){ uint64 v; asm volatile("mrs %0, cntpct_el0" : "=r"(v)); return v; }
static inline uint64 cntfrq(void){ uint64 v; asm volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v; }

#define BORDER_NORMAL 0xFFFFFFFFu   // white
#define BORDER_FOCUS  0xFF00FF00u   // bright green: the focused window

#define BG_COLOR      0xFFFFFFFFu  // desktop background: fb.c paints both halves white once

static uint32 owed[NPROC];         // framebuffer halves this window still owes a copy to (0..2)
static int    border_owed = 0;     // framebuffer halves still owed a border redraw after a focus move
static uint32 last_fg = 0xFFFFFFFFu;  // foreground_pid last seen, so we can notice focus moving
static uint32 clear_owed[NPROC];   // halves still owed a background wipe after this window closed
static bool   was_shown[NPROC];    // was this window composited last frame?

// Fill a w x h rectangle of the back buffer at (x, y) with a solid color.
static void fill(struct fb_info* fb, uint32 back, uint32 x, uint32 y,
                 uint32 w, uint32 h, uint32 color){
    for (uint32 j = 0; j < h; j++){
        uint32* row = fb->pixels + (back + y + j)*fb->pitch_w + x;
        for (uint32 i = 0; i < w; i++) row[i] = color;
    }
}

// A 2px border drawn in the gap just outside the window rectangle.
static void draw_border(struct fb_info* fb, uint32 back, struct rect* w, uint32 color){
    fill(fb, back, w->x - 2, w->y - 2, w->w + 4, 2, color);    // top
    fill(fb, back, w->x - 2, w->y + w->h, w->w + 4, 2, color); // bottom
    fill(fb, back, w->x - 2, w->y, 2, w->h, color);            // left
    fill(fb, back, w->x + w->w, w->y, 2, w->h, color);         // right
}

void compositor_tick(){
    if (timer_ticks() % REFRESH_TICKS == 0) {
        uint64 t_start = cntpct();
        struct fb_info* fb = fb_get();
        uint32 back = fb_backbuffer_y();   // the hidden half we draw this frame

        // A focus move owes both framebuffer halves a border redraw.
        if ((uint32)foreground_pid != last_fg){ border_owed = 2; last_fg = (uint32)foreground_pid; }

        // Copy each window's canvas onto the screen at the window's position.
        for (int i = 0; i < NPROC; i++){
            struct proc* proxy = &process_table[i];
            struct canvas *c = proxy->proc_canvas;
            uint32* src = (uint32*)proxy->canvas_pixels;

            // A window that just closed (shown last frame, gone now) owes a wipe
            // to BOTH halves; paint its area (content + 2px border) back to the
            // desktop background, or its stale pixels linger (e.g. BASIC's green
            // frame after BYE).
            if (was_shown[i] && !proxy->usesScreen) clear_owed[i] = 2;
            was_shown[i] = proxy->usesScreen;
            if (!proxy->usesScreen && clear_owed[i] > 0){
                fill(fb, back, proxy->window.x - 2, proxy->window.y - 2,
                     proxy->window.w + 4, proxy->window.h + 4, BG_COLOR);
                clear_owed[i]--;
            }

            // A completed new frame owes a copy to BOTH halves, so arm the counter to 2.
            if(proxy->usesScreen && c->changed){ owed[i] = 2; c->changed = 0; }

            // First copy: the finished frame is in the canvas.
            if(proxy->usesScreen && owed[i] == 2){
                // pitch_w = screen row stride; stride = canvas row stride.
                for (uint32 n = 0; n < c->height; n++){
                    memcpy(fb->pixels + (back + proxy->window.y + n)*fb->pitch_w + proxy->window.x,
                        src + n*c->stride,
                        c->width * sizeof(uint32));
                }
                owed[i] = 1;
            }
            // Second copy: that finished frame is now in the visible half (post-flip),
            // so copy it from there -- the same source your Quest 4 hold-back used.
            else if(proxy->usesScreen && owed[i] == 1){
                for (uint32 n = 0; n < c->height; n++){
                    memcpy(fb->pixels + (back + proxy->window.y + n)*fb->pitch_w + proxy->window.x,
                        fb->pixels + (FB_HEIGHT - back + proxy->window.y + n)*fb->pitch_w + proxy->window.x,
                        c->width * sizeof(uint32));
                }
                owed[i] = 0;
            }

            // Borders: NOT every refresh -- only while a focus move is owed, and into both halves.
            if(proxy->usesScreen && border_owed > 0){
                uint32 color = (proxy->processID == (uint32)foreground_pid)
                            ? BORDER_FOCUS : BORDER_NORMAL;
                draw_border(fb, back, &proxy->window, color);
            }
        }
        if (border_owed > 0) border_owed--;   // one refresh redraws one half's borders
        // The framebuffer is Normal non-cacheable, so pixel stores go to RAM, not
        // the cache -- but may still be in flight. One barrier makes sure the GPU
        // sees them before we flip the halves.
        asm volatile("dsb sy" ::: "memory");
        virt_call();   // present the hidden half

        // Time per frame: accumulate copy+present cost, report every few hundred frames.
        static uint64 acc = 0;
        static uint32 nframes = 0;
        acc += cntpct() - t_start;
        if (++nframes == COMPOSITOR_SAMPLE) {
            uint64 us = acc * 1000000 / (cntfrq() * nframes);
            DEBUG(printf("compositor: %lu us/frame (avg over %u)\r\n", us, nframes));
            acc = 0;
            nframes = 0;
        }

        wakeup(fb_get());   // the frame is up: release everyone in wait_for_vsync()
    }
}
