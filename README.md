# jumpdash

A gesture-controlled Geometry Dash clone. This is a latency-engineering project
with a game attached, not a game project with webcam input: every part of it exists
so that input-to-photon latency can be minimised and, more importantly, *measured*.

**Status: phase 1 complete.** Keyboard input, fixed-timestep sim, and the telemetry
rig that everything later is judged against. No computer vision yet.

---

## Build

Requires CMake ≥ 3.24 and a C++17 compiler. SDL2 is downloaded and hash-pinned by
CMake on MSVC; elsewhere it is found with `find_package` (`-DJUMPDASH_FETCH_SDL2=OFF`).

```sh
cmake -S . -B build
cmake --build build --config RelWithDebInfo
```

Run from the repository root so the default level path resolves:

```sh
./build/RelWithDebInfo/jumpdash.exe
```

## Running

| flag | meaning |
| --- | --- |
| `--level=PATH` | level JSON to load (default `levels/test01.json`) |
| `--telemetry=PATH` | CSV written on exit (default `latency.csv`) |
| `--novsync` | create the renderer without vsync |
| `--renderer=NAME` | force an SDL render driver (`direct3d`, `direct3d11`, `opengl`, …) |
| `--synthetic-hz=F` | fire jumps automatically at F Hz, no human needed |
| `--exit-after=SEC` | quit automatically after this long |

Keys: **space** jump, **R** restart, **F2** toggle vsync live, **Esc** quit.

Vsync defaults to on and can be flipped at launch (`--novsync`) or during a run
(F2), because vsync is worth up to a full frame of latency and the whole point is
to be able to measure with and without it.

## Levels

JSON, either a bare array of obstacles or an object carrying metadata:

```json
{
  "name": "test01 — warm-up",
  "length": 104.0,
  "obstacles": [
    { "type": "spike", "x": 14.0, "y": 0.0 },
    { "type": "block", "x": 34.0, "y": 0.0 }
  ]
}
```

One unit is one tile and also the cube's size; `y = 0` rests on the ground.
`spike` is lethal on contact (with a forgiving hitbox); `block` is solid — landable
from above, lethal from the side or below.

Two levels ship: `test01` (warm-up, hazards ≥ 10 units apart = 1.0 Hz) and `test02`
(three bursts, tightest section 5.0 units = exactly 2.0 Hz).

### The 2 Hz design constraint

A person can sustain roughly **2 jumps per second**, nowhere near the 5+ taps/sec
that real Geometry Dash demands in places. At the 10 units/s scroll speed that means
hazards can be no closer than **5.0 world units** sustained. The physics constants
were chosen so this falls out by construction: a jump covers exactly 5.0 units of
ground. Both shipped levels respect it.

This is a deliberate design decision, not an omission — a body is not a keyboard,
and a level that is unplayable by a human standing in a room is not a level.
`tools/validate_level.py` will enforce the rule mechanically in phase 4.

## Telemetry

Every input event is tracked across four stages and written to CSV on exit. Nothing
in the game loop allocates or locks: slots in a lock-free ring are claimed with one
atomic `fetch_add` and stamped in place as the event moves down the pipeline.

| stage | meaning |
| --- | --- |
| `t_signal_origin` | earliest instant software can attribute the intent to. Keyboard: the moment `SDL_PollEvent` returned it. Phase 2: `VideoCapture::read` return. |
| `t_decision` | classified as a jump and published to the mailbox |
| `t_consumed_by_sim` | the sim tick that read the mailbox |
| `t_present_returned` | `SDL_RenderPresent` returned for the frame showing the result |

An event that never reached a stage has an **empty** field there, never a zero, so
dropped signals are visible instead of quietly dragging the mean down.

The game prints its own distribution on exit. For more:

```sh
python tools/analyze_latency.py latency.csv
python tools/analyze_latency.py latency.csv --group-by=vsync
python tools/analyze_latency.py a.csv b.csv --applied-only --source=keyboard
```

Standard library only — no environment to set up.

### Flash marker

On the sim tick a jump impulse is applied, a solid white 100×100 rect is drawn in
the top-left for 3 frames. That is how a phone camera sees the exact moment the game
acted. Nothing else on screen is ever pure white, and the marker is drawn last so
nothing can occlude it.

---

## Measured — phase 1

Machine: Windows 11, 165 Hz display, MSVC 19.51, RelWithDebInfo. Synthetic input at
8 Hz, 12 s per configuration, 97 events each, `levels/test01.json`. Milliseconds.

### Latency budget, vsync on (default), D3D9

| stage | mean | p50 | p95 | max |
| --- | --- | --- | --- | --- |
| signal → decision | 3.136 | 3.031 | 5.942 | 7.027 |
| decision → sim | 0.057 | 0.001 | 0.001 | 5.488 |
| sim → present | 6.021 | 6.049 | 6.166 | 6.258 |
| **total** | **9.214** | **9.079** | **11.988** | **15.000** |

### The cost of vsync

| configuration | frame interval p50 | total p50 | total p95 | fps |
| --- | --- | --- | --- | --- |
| D3D9, vsync **on** | 6.057 | 9.079 | 11.988 | 165 |
| D3D9, vsync **off** | 0.159 | **0.274** | 0.531 | 5 899 |
| D3D11, vsync **on** | 6.061 | 9.556 | 11.980 | 164 |
| D3D11, vsync **off** | 0.047 | **0.166** | 2.134 | 10 829 |

**Vsync costs about 8.8 ms of software-visible latency**, which is what a 6.06 ms
refresh interval implies: roughly half a frame waiting for the poll plus a full
frame blocked in present.

The result that matters for everything after this point: **with vsync off the entire
software pipeline is ~0.3 ms.** The engine is not the bottleneck and will not become
one. Every millisecond worth arguing about from here lives in the camera, the
detector, and the display — which is exactly why phases 2 and 3 are where the work
is, and why this rig had to exist first.

`decision → sim` has a p50 of **1 µs** because the loop polls immediately before the
sim catch-up, so a signal is nearly always consumed by the very next tick.

### What these numbers cannot see

They stop at the moment `SDL_RenderPresent` returns. Compositor queueing, scanout,
and panel response are all after that and invisible to any timestamp on this side of
the call. The gap between the total above and the end-to-end figure from the 240 fps
protocol **is** the display latency. Measuring it is phase 4.

### Verification

- Physics invariants checked against a standalone harness: jump airtime, apex, and
  horizontal reach; no double jump and no air control; landing, wall death, spike
  death, completion; and 1000 ticks bit-identical across runs.
- Specifically confirmed that `grounded` never flickers while resting on ground or
  on a block — a flicker there would silently swallow jumps and show up as phantom
  latency.
- The keyboard path was exercised end to end (events recorded with the right source,
  applied impulses, and a 0–1 ms SDL queue age).
- `tools/analyze_latency.py` reproduces the in-process summary exactly.

---

## Layout

```
src/game/       game loop, physics, renderer, level loader
src/input/      input source definitions (JumpDetector lands in phase 2)
src/telemetry/  clock, lock-free ring buffer, CSV writer
tools/          Python: latency analysis (offline only, never in the runtime path)
levels/         JSON level definitions
clips/          recorded webcam clips + ground-truth labels (phase 3)
```

Python is for offline analysis only and never runs in the runtime path.

## Roadmap

- **Phase 1 — done.** Game, fixed-timestep sim, telemetry rig, flash marker.
- **Phase 2.** Camera capture thread, `JumpDetector` interface, atomic mailbox
  handoff, calibration, robustness resets.
- **Phase 3.** Three detectors — `pose`, `centroid`, `countermovement` — behind an
  offline replay eval harness built *before* any threshold is tuned.
- **Phase 4.** End-to-end ground truth with a 240 fps phone camera, level cadence
  validation, and the full latency budget per detector.
