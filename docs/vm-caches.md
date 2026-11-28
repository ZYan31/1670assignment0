# Performance with and without caches

Numbers from running on a Raspberry Pi 3B. For each configuration: `pi` run on
its own, then four `pong`s started together, with the compositor's per-frame
copy time reported once all four pongs are steady.

How each number is produced:
- **pi (ms)** — `user/pi.c` brackets `compute_pi()` with `ticks()` and prints the difference.
- **pong (frames/s)** — `user/pong.c` counts frames and prints frames/second with its PID every ~5 s.
- **Compositor (µs/frame)** — `kernel/compositor.c` reads `CNTPCT_EL0` around the copy-and-present
  work, averages over 300 frames, and prints under `DEBUG()` (build with `make DEBUG_LVL=1`). The values were averaged over 900 frames (waited for 3 printouts).

| Configuration | pi (ms) | pong (frames/s, each of four) | Compositor (µs/frame) |
|---|---|---|---|
| Caches off (Quest 4) | 3996 | 60, 60, 60, 60 | 59176 |
| Caches on, framebuffer as device memory | 544 | 60, 60, 60, 60 | 4205 |
| Caches on, framebuffer Normal non-cacheable (Part B choice) | 545 | 60, 60, 60, 60 | 4125 |

## Framebuffer memory-type choice (Part B)

The option chosen for the caches was option 2 - mapping the framebuffer as **Normal non-cacheable memory** (`MAIR` slot 2 = `0x44`, `DESC_FB_PAGE_ATTR`) Pixels are written once, then read by the GPU.

Positives:
- Write-combined stores burst to RAM, so writes stay fast.
- The GPU reads the pixels straight from RAM.
- Skips the per-line `dc cvac` clean every frame.
- Leaves the shared L2 free for other processes.

Negatives:
- Needs one `dsb sy` before the mailbox flip.

Caches on vs. off dominates. The most important factor is whether the cahce is on or off, with the memory type being a second-order effect. 
With caches on, the compositor drops ~14× (59176 → ~4100 µs/frame) once canvas compositing is cached. Framebuffer memory type is second-order —
Device (4205 µs) and Normal non-cacheable (4125 µs) differ by ~2%, since the cost is reading the cached canvases, not framebuffer writes. Normal non-cacheable edges ahead and skips per-frame cache maintenance.
