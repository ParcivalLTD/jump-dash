# Decisions

Choices the spec did not pin down. Each is the lower-latency option unless noted,
with a one-line justification. Newest phase last.

## Phase 1 — game + instrumentation

### Loop and input path

- **Loop order is poll → sim catch-up → draw → present.** Polling immediately
  before the sim runs means a signal is acted on by the very next tick; with vsync
  on, `SDL_RenderPresent` blocks until vblank, so the next poll lands just after a
  flip, which is the earliest possible moment in the frame.
- **The jump impulse is applied before integration inside the tick, not after.**
  Applying it after would push the visible response one tick (4.167 ms) later for
  no benefit.
- **No jump buffering.** A jump pressed while airborne is dropped, not queued for
  the next landing. Buffering is a playability nicety that would hide real latency
  by making late input look on-time — it is the one feature most likely to corrupt
  the thing this project measures.
- **Single-slot mailbox, first-signal-wins.** An unconsumed signal is at most one
  sim tick old, so the earlier one is always the more urgent. Superseded signals
  are still written to the CSV with empty sim/present stamps, so the analysis tool
  counts them as dropped rather than losing them silently. Phase 2 replaces the
  producer with the camera thread without changing this contract.
- **`t_signal_origin` for the keyboard is the instant `SDL_PollEvent` handed us the
  event.** Everything earlier (switch, USB, driver, OS queue) is invisible to
  software; naming it honestly is better than inventing a number. `sdl_queue_age_us`
  is recorded alongside it as observability — it exposes a loop polling too slowly —
  but is deliberately not treated as a latency stage because its source resolution
  is only 1 ms.
- **Auto-repeat is ignored** (`event.key.repeat != 0`). A held key is one intent.

### Simulation

- **`kSupportTolerance` (0.02 units) decouples "standing on a surface" from
  "penetrating it".** A resting cube dips by `g·dt² ≈ 0.0011` units per tick. With a
  naive penetration-only test, `grounded` flickers false for ~3 ticks after every
  landing and silently swallows any jump pressed in that window — up to 12.5 ms of
  input loss that would have shown up as phantom latency. Verified absent.
- **Physics constants are chosen as a set, not tuned by feel.** `v0 = 16`, `g = 64`
  give a 0.5 s airtime and a 2.0 unit apex; at `10 units/s` of scroll that is 5.0
  units of ground per jump, which is exactly the spacing implied by the 2 Hz
  sustainable human jump cadence that phase 4 enforces. The numbers were picked so
  the level geometry and the human cadence ceiling agree by construction.
  Explicit Euler at 240 Hz undershoots the analytic values by ~0.8% (measured
  airtime 0.496 s, apex 1.967, reach 4.958); accepted rather than switching
  integrators, because determinism and cheapness matter more than exactness here.
- **Death restarts instantly and in place** — no death animation, no delay. A
  restart pause would add a variable-length hole in the latency record.
- **Monotone cursor for collision.** The cube only moves right, so the obstacle
  scan advances a single index instead of searching. O(1) amortised, no allocation.

### Telemetry

- **Timestamps are stored as int64 nanoseconds relative to a process epoch**, not as
  absolute `steady_clock` values. Absolute values are meaningless across runs and
  large enough to lose precision when a tool parses them as a double.
- **A stage that never happened is written as an empty CSV field, never as 0.** A
  zero would silently pollute every mean; empty forces the analysis tool to treat it
  as missing.
- **Ring slots carry a sequence number and are validated on every late stamp**, so a
  wrapped ring can never let a stale handle corrupt a live event.
- **The game prints its own distribution on exit** in addition to writing the CSV, so
  the rig is useful without leaving the terminal. The Python tool is the richer view
  and independently reproduces the same numbers (cross-checked, they match exactly).

### Build and presentation

- **Hand-written JSON parser (~250 lines) instead of vendoring nlohmann/json.**
  Keeps the runtime dependency list at exactly SDL2 (OpenCV joins in phase 2) and
  avoids a 25k-line header in a project whose point is knowing what the machine is
  doing. It runs at level load only and is on no latency-critical path.
- **No SDL_ttf and no on-screen text.** Avoids a font dependency, and more
  importantly guarantees the flash marker is the only pure-white thing on screen,
  so the phone camera in phase 4 cannot mistake anything else for it. Stats go to
  the console.
- **Render driver left at SDL's default (`direct3d`, i.e. D3D9) — measured, not
  assumed.** D3D11 was benchmarked head to head and is not better here: with vsync
  on it was marginally worse (p50 9.56 ms vs 9.08 ms) and with vsync off it wins on
  median (0.17 ms vs 0.27 ms) but loses badly on p95 (2.13 ms vs 0.53 ms). No
  significant win, so the default stands. `--renderer=NAME` exists to re-measure on
  other hardware.
- **`SDL_RenderSetVSync` was verified to return success on all four available
  drivers** before the F2 runtime toggle was documented as working.
- **Default build type is RelWithDebInfo.** An unoptimised default would make every
  number in this repo a lie; debug symbols are kept for profiling.
- **SDL2 is a pinned prebuilt binary fetched by CMake with a SHA256.** Reproducible
  and it does not put a source build of SDL between the user and a measurement.
- **`--synthetic-hz` and `--exit-after` are measurement affordances, not gameplay.**
  They let the pipeline be characterised with no human in the loop, which is how
  every number in the README was produced. Synthetic events use their *scheduled*
  fire time as `t_signal_origin` (not the moment the loop noticed them), mirroring
  the camera case where capture precedes detection, so the loop's own polling
  granularity stays visible instead of being hidden.
