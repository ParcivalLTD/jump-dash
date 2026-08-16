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

---

## Phase 2 — camera capture + detector interface

### Camera, all of it measured on the reference machine first

- **MSMF is the default Windows backend, chosen on measurement.** Head to head at
  320x240: MSMF 28–30 fps, DSHOW 23–25 fps. MSMF also honours
  `CAP_PROP_BUFFERSIZE` (reads back 1) where DSHOW reports −1, i.e. unsupported —
  and a queued frame is pure added latency. The cost is that MSMF refuses the
  MJPG FOURCC (`set` returns failure) while DSHOW accepts it; taken anyway,
  because the device hands back decoded BGR either way and the frame rate and the
  buffer depth are the parts that actually move latency. `--camera-backend`
  exists to re-measure elsewhere.
- **320x240 by default**, the lowest resolution the spec suggests trying. It
  streams at the same 30 fps as 640x480 on this device, so the smaller frame is
  free and makes every downstream CV operation cheaper.
- **Every configured property is verified by reading it back, never assumed.**
  Drivers routinely return success from `set()` and then ignore the value: this
  one does exactly that for exposure. `CameraOpenReport` records what actually
  took effect and the pipeline prints it at startup.
- **This device ignores manual exposure and does not support auto-white-balance
  control at all** (`AUTO_WB`, `GAIN`, `WB_TEMPERATURE` all read −1). The spec
  asks for fixed low exposure to cut motion blur and steady the frame interval;
  that is not achievable here. The code still asks, verifies, and prints a loud
  warning rather than quietly pretending it worked. See the README.
- **Frame timestamps are taken immediately after `read()` returns**, before any
  processing, and that instant is `t_signal_origin` for anything derived from the
  frame. Everything before it is the sensor and the driver, and no timestamp on
  this side can see it.
- **Achieved rate and interval jitter are logged, never the requested value.**
  The device reports 30.0 fps and delivers 29.99, but the interval p99 is 71 ms
  against a p50 of 32 ms — the mean would have hidden that entirely.
- **A stalled camera pauses the game and triggers a rate-limited reopen** (one
  attempt per 5 s). This device wedges into a state where every `read()` returns
  only after a driver timeout — 1000 ms on DSHOW, 10 000 ms on MSMF — after rapid
  open/close cycles or an abruptly killed process. It recovers on its own after
  roughly 45 s idle, and it is completely stable under the pattern the game
  actually uses: 1201 frames, zero failures, zero stalls over a 40 s session.
  Reopening is rate-limited precisely because hammering it is what wedges it.

### Calibration

- **The background is learned first, on an empty scene, and only then does the
  subject step in and hold for three seconds.** A subject who is already standing
  still cannot be segmented from an unknown background: with no motion and no
  prior model there is nothing to separate them by. Any protocol that claims
  otherwise is guessing. So the sequence is empty scene → step in → hold, with
  each stage prompted and logged.
- **The hold restarts, loudly, if the subject moves more than 15% of body height
  or leaves frame.** A calibration quietly taken from a moving subject would
  poison every threshold derived from it for the rest of the session.
- **Every threshold is stored as a fraction of body height**
  (`CalibrationProfile::fraction_of_body`) so the system does not care how far
  back the player stands. Pixels never appear as literals in detector logic.
- **Per-pixel noise is the temporal standard deviation over the hold window**,
  averaged across the frame. Because the frame is mostly background, this
  characterises the sensor rather than the subject, which is what the robustness
  thresholds need.
- **MOG2 learning rate drops to 0.001 after calibration.** Fast enough to track
  slow lighting drift, slow enough not to absorb a player standing between jumps.
  Known limitation: a player who stands still for more than ~20 s fades into the
  background and trips `subject-lost`. That is the honest failure and it is
  logged; phase 3 revisits it once the detectors state their own needs.

### Handoff and robustness

- **The mailbox is a seqlock with a trivially copyable payload.** The payload
  copy in `consume()` races with `publish()` by the letter of the standard —
  inherent to every seqlock — and is made safe in practice by the trivially
  copyable requirement plus acquire/release fences, and safe in fact by the
  generation recheck that discards torn reads. Verified under real contention:
  3 000 000 publishes against a concurrent consumer produced zero torn reads and
  zero out-of-order values.
- **Latest-wins, and superseded signals are dropped rather than queued.** A jump
  signal that has been superseded is stale by definition; the game should act on
  the newest estimate rather than work through a backlog.
- **Reset reasons are ordered by diagnosis, not by which test fires first.** A
  subject walking out of frame also collapses the foreground area, so the area
  test would otherwise win and log `area-jump` for something that is plainly
  `subject-lost`. Getting the name right is the entire point of logging a reason.
  As a bonus the specific case trips on the first frame instead of waiting out
  the lost-frame counter.
- **Lighting is judged against a slow EMA with a floor of 6σ or 10 grey levels**,
  so dusk does not trip it but a lamp switching on does. Verified both ways.
- **Pausing drops any pending jump instead of banking it.** A jump pressed while
  the game was paused is not one the player meant to make on resume, and firing
  it later would be both wrong and a fabricated latency measurement.
- **The game pauses whenever the input side is not `Ready`**, including during
  calibration. A paused game is honest; one driven by garbage events is not.

### Build

- **OpenCV is a hard dependency now, not a CMake option.** The spec's stack lists
  it, phase 2 onward is unusable without it, and gating it would sprinkle
  `#ifdef` through the app for a configuration nobody wants. The pose model in
  phase 3 stays gated, as the spec requires.
- **The prebuilt OpenCV ships `vc16` (v142) binaries and we compile with v145.**
  This rides Microsoft's C++ binary-compatibility guarantee for v140–v143 and
  onward; it was verified by building and running rather than assumed, including
  calls that cross the STL boundary (`findContours` with
  `std::vector<std::vector<cv::Point>>`). `RelWithDebInfo` is mapped to the
  Release import so it links against the release runtime, matching the prebuilt.
- **OpenCV is cached outside the build tree** (`%LOCALAPPDATA%/jumpdash/opencv`)
  so wiping `build/` does not cost another 185 MB download. The release is a
  7-Zip self-extracting `.exe`, which libarchive cannot read, so CMake asks it to
  extract itself.
- **Detectors receive the raw frame, per the spec's fixed interface.** The
  pipeline separately computes a silhouette for calibration and robustness, so a
  phase 3 detector that also wants a foreground mask will duplicate that work.
  Flagged rather than pre-solved: phase 3 should decide whether to share the
  extractor once the three detectors' real needs are known.
