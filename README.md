# jumpdash

A gesture-controlled Geometry Dash clone. This is a latency-engineering project
with a game attached, not a game project with webcam input: every part of it exists
so that input-to-photon latency can be minimised and, more importantly, *measured*.

**Status: phase 2 complete.** Keyboard input, fixed-timestep sim, the telemetry rig
that everything later is judged against, and the camera capture pipeline with
calibration, a lock-free handoff, and robustness resets. No detectors yet —
those are phase 3, so the camera path produces no jumps by design.

---

## Build

Requires CMake ≥ 3.24 and a C++17 compiler. SDL2 and OpenCV 4 are downloaded and
hash-pinned by CMake on MSVC; elsewhere they are found with `find_package`
(`-DJUMPDASH_FETCH_SDL2=OFF`, `-DJUMPDASH_FETCH_OPENCV=OFF`, or set `OpenCV_DIR`).
OpenCV is cached in `%LOCALAPPDATA%/jumpdash/opencv` so wiping `build/` does not
re-download 185 MB.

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
| `--camera` | run the camera capture + calibration pipeline |
| `--camera-index=N` | device index (default 0) |
| `--camera-backend=B` | `msmf`, `dshow`, `v4l2`, `avfoundation`, `any` |
| `--camera-size=WxH` | capture resolution (default 320x240) |
| `--camera-fps=F` | requested fps; the *achieved* rate is what gets logged |
| `--no-fix-exposure` | leave auto-exposure and auto-white-balance alone |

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

---

## The camera — phase 2

`--camera` starts a capture thread separate from the game loop. It configures the
device, calibrates against the player, watches for conditions that would make any
detector's output garbage, and hands jump signals to the game through a lock-free
mailbox. Phase 2 ships **no detectors**, so no jumps are produced yet; everything
around them is in place and measured.

### Calibration protocol

A subject who is already standing still cannot be separated from an unknown
background — with no motion and no prior model there is nothing to separate them
by. So calibration runs in stages, each one prompted and logged:

1. **Empty the frame.** The background model is learned from a still, empty scene.
2. **Step in.** The pipeline waits until somebody is clearly present.
3. **Hold for 3 seconds.** Body height, floor line, resting centroid, resting
   foreground area, and per-pixel sensor noise are measured over the window.

The hold restarts if the subject moves more than 15% of body height or leaves
frame, because a calibration silently taken from a moving subject would poison
every threshold derived from it. **All thresholds are stored as fractions of body
height**, so the system does not care how far back the player stands.

### Robustness

The game **pauses** rather than acting on signals it cannot stand behind. Every
reset is logged with its reason and shows as a coloured border:

| reason | trips when |
| --- | --- |
| `subject-lost` | nobody in frame, or the foreground collapses |
| `area-jump` | foreground area changes abruptly while the subject is still there |
| `lighting-shift` | scene luminance moves past 6σ of measured sensor noise |
| `camera-stall` | the device stops delivering frames |

Reason ordering is about diagnosis, not detection order: a subject walking out of
frame also collapses the area, so that case is attributed to `subject-lost` rather
than letting `area-jump` win the race and log the wrong cause.

### Measured — this camera

`GENERAL WEBCAM` (USB), MSMF, 320x240, 40 s continuous session:

| metric | value |
| --- | --- |
| achieved rate | **29.99 fps** over 1201 frames |
| read failures / stalls | **0 / 0** |
| frame interval p50 | 32.05 ms |
| frame interval p95 / p99 / max | 48.89 / 71.03 / 80.41 ms |
| interval stddev | 15.26 ms |

**This is now the whole latency budget.** A 30 fps camera means ~33 ms between
frames, and the p99 interval is 71 ms. Against that, the entire software pipeline
measured in phase 1 — 0.3 ms with vsync off — is a rounding error. Every
millisecond worth arguing about from here lives in the camera and the detector.

That makes the phase 3 `countermovement` detector the main event rather than a
nice idea: firing on the preparatory dip, 150–250 ms *before* takeoff, is the only
mechanism available that can beat the camera's own sampling interval.

### Known limits of this device

These are properties of the hardware, established by measurement, not workarounds:

- **30 fps is the ceiling.** The device reports 30.0 and requesting 60 or 120
  makes it hang rather than comply.
- **Manual exposure is ignored.** `set()` reports success and the value never
  changes; `AUTO_WB`, `GAIN`, and `WB_TEMPERATURE` all read −1 (unsupported). The
  spec's fixed-low-exposure step to cut motion blur and steady the interval is not
  achievable here. The pipeline still asks, verifies by reading back, and prints a
  warning rather than pretending it worked.
- **MJPG is refused by MSMF** (accepted by DSHOW). MSMF was kept anyway: it is
  faster and it honours `BUFFERSIZE=1`, which DSHOW does not support at all.
- **It wedges under abuse.** Rapid open/close cycles or an abruptly killed process
  put it in a state where every `read()` returns only after a driver timeout
  (1000 ms DSHOW, 10 000 ms MSMF). It recovers on its own after ~45 s idle, and it
  is completely stable under the pattern the game actually uses. The pipeline
  detects the stall, pauses, and retries the open at most once every 5 s.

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

Phase 2:

- The mailbox was run under real cross-thread contention: **3 000 000 publishes
  against a concurrent consumer, zero torn reads and zero out-of-order values**,
  with a checksummed payload to catch tearing.
- The calibration state machine was driven with synthetic frames through every
  path: background learned, subject detected, 3 s hold completed with body height,
  floor line, and sensor noise recovered to within a pixel and a grey level of
  ground truth — plus both restart paths (subject moves, subject leaves).
- Each robustness reason was provoked and confirmed to fire with the correct
  diagnosis, and gradual lighting drift confirmed *not* to trip.
- The full pipeline was run against the real camera for 40 s: device configured,
  background learned, game correctly paused for 100% of frames while the input
  side was not ready.

Not yet exercised: the path from a calibrated subject through to `Ready`, which
needs a person in front of the camera. Its logic is covered by the synthetic tests
above, but it has not been run against a live body.

---

## Layout

```
src/game/       game loop, physics, renderer, level loader
src/input/      camera capture, JumpDetector interface, mailbox, calibration,
                robustness monitor, pipeline thread
src/telemetry/  clock, lock-free ring buffer, CSV writer, stats helpers
tools/          Python: latency analysis (offline only, never in the runtime path)
levels/         JSON level definitions
clips/          recorded webcam clips + ground-truth labels (phase 3)
```

Python is for offline analysis only and never runs in the runtime path.

## Roadmap

- **Phase 1 — done.** Game, fixed-timestep sim, telemetry rig, flash marker.
- **Phase 2 — done.** Camera capture thread, `JumpDetector` interface, seqlock
  mailbox handoff, calibration, robustness resets.
- **Phase 3.** Three detectors — `pose`, `centroid`, `countermovement` — behind an
  offline replay eval harness built *before* any threshold is tuned.
- **Phase 4.** End-to-end ground truth with a 240 fps phone camera, level cadence
  validation, and the full latency budget per detector.
