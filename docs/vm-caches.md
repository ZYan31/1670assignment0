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
| Caches off (Quest 4) | 3996 | 60, 60, 60, 60 | _pending `DEBUG_LVL=1` run_ |
| Caches on, framebuffer as device memory |  |  |  |
| Caches on, your framebuffer choice from Part B (if not device memory) |  |  |  |
