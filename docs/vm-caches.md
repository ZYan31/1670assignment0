# Performance with and without caches

Numbers from running on a Raspberry Pi 3B. For each configuration: `pi` run on
its own, then four `pong`s started together, with the compositor's per-frame
copy time reported once all four pongs are steady.

How each number is produced:
- **pi (ms)** — `user/pi.c` brackets `compute_pi()` with `ticks()` and prints the difference.
- **pong (frames/s)** — `user/pong.c` counts frames and prints frames/second with its PID every ~5 s.
- **Compositor (µs/frame)** — `kernel/compositor.c` reads `CNTPCT_EL0` around the copy-and-present
  work, averages over 300 frames, and prints under `DEBUG()` (build with `make DEBUG_LVL=1`).

| Configuration | pi (ms) | pong (frames/s, each of four) | Compositor (µs/frame) |
|---|---|---|---|
| Caches off (Quest 4) | 3996 | 60, 60, 60, 60 | 59176 |
| Caches on, framebuffer as device memory | _TODO (Pi)_ | _TODO_ | _TODO_ |
| Caches on, framebuffer Normal non-cacheable (Part B choice) | 545 | 60, 60, 60, 60 | 4125 |

## Framebuffer memory-type choice (Part B)

I map the framebuffer as **Normal non-cacheable** (`MAIR` slot 2 = `0x44`,
`DESC_FB_PAGE_ATTR`). The compositor's framebuffer traffic is write-dominated
streaming — pixels are written once and consumed by the GPU — so caching buys
little while costing a per-line `dc cvac` clean every frame and polluting the
shared L2 that every process uses. Non-cacheable stores still get write-combined
into bursts, so they stay fast, and the GPU sees them with no cache maintenance;
the only cost is a single `dsb sy` before the mailbox flip to make sure the last
pixels have left the write buffer. Device memory would need no barrier at all but
serializes every store (`nGnRnE`), which is far slower — that's the trade-off the
table's second row measures against.
| Caches on, framebuffer as device memory |  |  |  |
| Caches on, your framebuffer choice from Part B (if not device memory) |  |  |  |
