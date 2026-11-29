# Design: GPU-accelerated compositing on the Raspberry Pi 3B (VideoCore IV / V3D)

Status: **APPROVED — building.** Approved 2026-11-29. Foundation-first; each stage
is an independently flashable commit on `main`.
Date: 2026-11-29. Target: Raspberry Pi 3B (BCM2837, VideoCore IV). Branch: `main`.

## Intent and why

Today `kernel/compositor.c` composites every frame with the CPU: for each window
it `memcpy`s the window's canvas onto both framebuffer halves, row by row
(`compositor.c:74` and `:84`). That is a lot of CPU cycles spent moving pixels
that dedicated hardware could move instead.

The Pi's GPU — the VideoCore IV "V3D" 3D unit — can fill rectangles and copy
images (as textured rectangles) on its own, driven by *control lists* the CPU
builds in memory. Moving compositing onto the V3D frees the CPU and is the
course's 100-point GPU quest. The payoff we must *demonstrate* is first that the
GPU can draw at all (a rectangle you can see), then that it is faster than the CPU
copy, measured with the timing hook the compositor already has (`compositor.c:108`).

## How this gets tested (the governing constraint)

**The only way onto real 3B hardware is the course grading server.** You submit a
`kernel8.img`; the server runs it on a Pi 3B and hands back output. You can run it
**with the framebuffer or without** — so there are two possible evidence channels
and I cannot assume which you'll use on a given run:

- **Framebuffer run** → you get back a *picture of the screen*.
- **Serial run** → you get back the *UART text log*.

**Design rule: every stage's evidence must be legible on *either* channel alone.**
Each stage prints its result over serial **and** paints it on the framebuffer, so a
screenshot is self-explanatory and a serial-only run is equally conclusive. No
stage's proof depends on a cable I ask you to read in real time — there is no such
cable; there is only what the server returns.

### The one load-bearing assumption

The grading server runs this on a **real Pi 3B**, where the V3D exists and powers
up. (QEMU does not emulate the V3D at all.) Everything here is premised on that. If
the grading server is secretly QEMU-backed, the V3D path cannot be demonstrated
there and we'd fall back to the DMA approach (see "Approaches considered"). Stage 1
is explicitly the cheap test of this assumption: it reports whether the V3D is
alive before we invest in the pipeline.

## Goals

1. **Prove the V3D is alive** on the grading server's hardware: power it up via the
   mailbox and read its identity register. Report pass/fail on both channels.
2. **Draw with the V3D**: fill a rectangle via a control list, into the
   framebuffer, visibly — next to an identical rectangle the CPU drew, so the two
   can be compared at a glance.
3. **Composite with the V3D**: blit each window's canvas as a textured rectangle,
   replacing the CPU `memcpy` path (later; after the rectangle demo works).
4. **Evidence of speed**: report GPU-vs-CPU per-frame time over serial, both numbers.

## Non-goals

- Pi 4 / VideoCore VI (V3D 4.x) — different hardware; out of scope (that's the
  separate `pi4-port` work).
- QPU general compute, GPU_FFT, or anything beyond compositing.
- Making the CPU path go away. It stays as a fallback and as the baseline we
  measure against (a compile-time switch selects CPU vs GPU).

## Anti-goals (how this fails even if it "works")

- A version that only runs under QEMU. QEMU does **not** emulate the V3D, so
  correctness is defined on the grading server's real hardware only. A build that
  "passes" because the V3D code is stubbed out is a failure.
- Silent corruption: GPU writes to the wrong addresses (cache/bus-address bugs)
  that look fine sometimes. Every stage must paint a concrete, checkable result.
- A speed "win" that's actually the CPU doing the work (e.g., we wait on the GPU
  by busy-polling and never offloaded anything). The measurement must isolate CPU
  cost.
- Evidence that only exists on a channel this run didn't produce (a serial line on
  a framebuffer-only run, or vice-versa). Hence: both channels, every stage.

## Constraints

- **Grading-server iteration, dual-channel evidence.** No QEMU for the V3D. Each
  stage is independently flashable and prints its result to **both** serial and the
  framebuffer. Small, verifiable milestones.
- **Pi 3B specifics.** V3D register block at ARM-physical `0x3FC00000`
  (bus `0x7EC00000`) — already inside the device-mapped peripheral window
  (`PERIPHERALS_BASE..LIMIT` = `0x3F000000..0x3FFFFFFF`), so **no new MMU
  mapping is needed** to reach the V3D registers.
- **GPU sees bus addresses, and coherency matters.** The V3D reads control
  lists and textures through the VideoCore bus, not the ARM cached view. Buffers
  the GPU reads/writes must be GPU-coherent. We get them from the mailbox
  (allocate + lock → bus address), not from `kalloc` (cached RAM), to avoid
  cache-coherency bugs. The framebuffer is already GPU memory — but `fb.c:92`
  **discards** the bus address the mailbox returned (`mbox_buf[28]`), keeping only
  a masked CPU pointer. Stage 0 captures that bus address; the V3D renders to it.
- **Keep the CPU path intact and revertible.** Work on `main`, committed in small
  steps; the GPU path is additive and selectable, so any commit can be reverted
  without losing the working CPU compositor.

## Approaches considered

1. **V3D foundation-first (CHOSEN).** Power-up + identity read, then one filled
   rectangle shown beside a CPU-drawn twin, then textured blits. De-risks the
   hardest part (getting the V3D to execute a control list at all) with the
   smallest visible proof before investing in the full pipeline. Best fit for
   grading-server, dual-channel iteration.
2. **DMA copy first, then V3D.** Offload the compositor `memcpy` to the BCM2835
   DMA engine (a 2D strided copy) for a quick, likely-to-work speedup, then do
   V3D. Rejected as the primary path: DMA is not the V3D 3D unit the quest asks
   for. Kept as the fallback if Stage 1 shows the V3D never powers up on the
   grading server.
3. **Straight to full V3D in the compositor.** Rejected: slowest path to first
   evidence, highest risk, hardest to debug when the first run shows a black screen.

## The plan (how), stage by stage

Each stage is one or more commits and is independently flashable. "Both channels"
below always means: a serial line **and** a framebuffer mark that say the same thing.

### Stage 0 — Scaffolding + capture the framebuffer bus address (no behavior change)

- New files `kernel/drivers/v3d.{c,h}` with the V3D register map (base
  `0x3FC00000`, offsets for `IDENT0..2`, and the control-list / rendering
  registers we'll need later: `V3D_CT0CS/CT1CS`, `V3D_CT0CA/CT1CA`,
  `V3D_CT0EA/CT1EA`, `V3D_PCS`, `V3D_BFC`, `V3D_RFC`, `V3D_SRQPC/UA/UL/CS`,
  `V3D_L2CACTL`, `V3D_SLCACTL`).
- New files `kernel/drivers/gpu_mem.{c,h}`: a thin wrapper over the mailbox for
  "allocate + lock GPU memory → bus address" and "unlock + free".
- `fb.c` / `fb.h`: add `uint32 bus_addr` to `struct fb_info` and store the raw
  `mbox_buf[28]` (the GPU bus address) before masking. Nothing reads it yet.
- No call sites change behaviorally. Commit: "v3d: register map + GPU-memory
  scaffolding; keep fb bus address".

### Stage 1 — Power up and prove the V3D is alive  ← first flash

- Extend `kernel/drivers/mbox.h` with the property tags we need:
  `ENABLE_QPU` (`0x00030012`), `ALLOCATE_MEMORY` (`0x0003000c`),
  `LOCK_MEMORY` (`0x0003000d`), `UNLOCK_MEMORY` (`0x0003000e`),
  `RELEASE_MEMORY` (`0x0003000f`), and `SET_CLOCK_RATE` (`0x00038002`) for the
  V3D clock.
- `v3d_init()`: mailbox-enable the QPU/V3D, then read `V3D_IDENT0`. Expect
  `0x02443356` ("V3D").
- **Evidence, both channels:**
  - Serial: `v3d: IDENT0=0x02443356 (alive)` or a loud failure line with the value.
  - Framebuffer: paint a wide bar across the top of the screen — **green** if
    IDENT0 matched, **red** if not. A screenshot alone then tells you pass/fail.
- Called from `kernel_main` after `fb_init()`.
- Commit: "v3d: mailbox power-up + identity check (Stage 1)".

### Stage 2 — The CPU-vs-GPU rectangle demo  ← the deliverable you asked for

Two rectangles, same size and color, side by side on one screen: the **left** one
filled by the CPU (the existing `fill()` style), the **right** one filled by the
**V3D**. If both squares are present and identical, the GPU drew — visible proof at
a glance, and the natural before/after for the speedups that follow.

The V3D is tile-based: you submit a **binning** control list (geometry → per-tile
lists) and then a **rendering** control list (per-tile: load, run the fragment
shader, store to memory). To fill the right rectangle we need:

- GPU buffers (from Stage 0's `gpu_mem`): tile state, tile allocation, the two
  control lists, vertex data, and a tiny fragment shader.
- A minimal **fragment shader**: a few QPU instructions that write the constant
  fill color to the Tile Buffer (hand-assembled machine code — the smallest
  possible; documented inline).
- Binning CL: tile binning mode config → viewport/clip → shader state → the
  rectangle's vertices → flush. Kick via `V3D_CT0CA/CT0EA`, wait on `V3D_BFC`.
- Rendering CL: clear/load tile → store config pointing at the **framebuffer's bus
  address + the back-buffer row offset** → per-tile store → wait on `V3D_RFC`.
- Then `virt_call()` to present, and hold the frame so the server captures it.
- A thin selector so the demo can draw the right rectangle with the CPU too (for an
  A/A sanity check) — default is CPU-left / GPU-right.
- **Evidence, both channels:**
  - Framebuffer: two identical rectangles. Left = CPU, right = GPU. Equal ⇒ pass.
  - Serial: `v3d: demo rect — BFC=… RFC=…` confirming the GPU actually ran the
    lists (counters advanced), plus a readback check of a GPU-written pixel.
- Commits, smallest-first: tile/CL buffer setup; the fill shader; the binning CL;
  the rendering CL; "draw the GPU rectangle beside the CPU one". Each flashable.

### Stage 3 — Composite windows as textured rectangles + measure speed  ← later

Only after Stage 2's rectangle is solid. "Then we can consider other speedups."

- Generalize Stage 2's solid rectangle to a **textured** quad whose texture is a
  window's canvas (V3D texture config unit → canvas's GPU-visible address; the
  fragment shader samples it).
- Add a selector in `compositor.c` so a frame is composited **either** by the
  existing CPU `memcpy` path **or** by submitting V3D textured quads — same visual
  result, two code paths.
- **Evidence (the quest's point):** with the existing timing hook
  (`compositor.c:108`), print per-frame microseconds for CPU vs GPU across a few
  hundred frames. Report both over serial.
- Open question, revisited here (not blocking Stage 1/2): CPU-vs-GPU selector as a
  compile-time flag (`make GPU=1`) or a runtime toggle (a key in the shell). A
  runtime toggle makes the speed comparison a single boot; a compile flag is
  simpler. Default assumption: **compile-time flag**.

## Testing strategy

- I build; you submit `kernel8.img` to the grading server (same `sdcard/` flow) and
  tell me what came back — the screenshot, the serial log, or both, whichever you
  ran. That report is the test oracle; I can't see the V3D myself.
- QEMU stays useful only as a **CPU-path regression check**: the rest of the kernel
  must still boot clean on `raspi3b` after each change (I run that here). The V3D
  path is inactive under QEMU — guarded to no-op when `IDENT0` doesn't read back,
  so a QEMU boot never crashes on missing V3D.

## What's left to the builder (me)

- Exact QPU fill/texture shader machine code: hand-assembled during Stage 2,
  documented instruction by instruction.
- Exact GPU-memory sizes/alignment for tile state and CL buffers: derived from the
  rectangle/framebuffer size during Stage 2.
- Exact bar/rectangle positions and colors for the on-screen evidence.

## Rollback

Every stage is additive and committed separately on `main`. The CPU compositor is
never deleted, only bypassed behind a selector. Reverting any commit (or the whole
range) restores the current CPU-only behavior with no leftover state.
