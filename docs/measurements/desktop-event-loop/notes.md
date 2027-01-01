# Desktop event-loop measurement (issue #21)

Before/after evidence for the event-driven event loop, recorded with the
`desktop.event-loop` method (`contracts/measurement/methods/desktop-event-loop.json`)
and validated by `tools/measurement/validate.py`.

| | Before | After |
| --- | --- | --- |
| Loop | `SDL_PollEvent` + `SDL_Delay(16)` | `SDL_WaitEventTimeout` + `LoopScheduler` |
| Commit | `ddfc56f` (harness on the polling loop) | `ae1ab30` (event-driven loop) |
| Result | `before-result.json` | `after-result.json` |

Both results share one comparability key (`c4b76db1…`): same method, build
preset (`desktop-release-x64`, release), compiler (clang++ 23.1.2), host
(Windows, AMD Ryzen 5 5500U, 12 logical CPUs), and workload parameters. They
are directly comparable.

## Median results (primary statistic)

| Metric | Unit | Before | After | Change |
| --- | --- | --- | --- | --- |
| `idle_cpu` | percent | 6.771 | 0.000 | idle no longer burns CPU |
| `wakeups` | wakeups/s | 58.647 | 1.000 | ~59x fewer loop wakeups |
| `input_frame_latency` | ms | 18.0 | 2.0 | ~9x faster input response |

## Interpretation

- **idle_cpu → ~0.** The polling loop redrew the whole UI ~60 times a second
  even when nothing changed. The event-driven loop renders only on an event,
  on the 1 Hz boundary while something is scheduled, or after the auto-lock
  rebuilds the screen; an idle wake while nothing is scheduled renders nothing.
  On the measured (creation-screen) state the process CPU during idle windows
  rounds to zero.
- **wakeups ~58.6/s → ~1/s.** The `SDL_Delay(16)` cadence became ~60 wakeups/s.
  The loop now blocks in `SDL_WaitEventTimeout` and wakes on the scheduler's
  1 Hz boundary or on real events, so an idle loop wakes about once a second.
- **input_frame_latency ~18 ms → ~2 ms.** A polled loop could hold an input for
  up to a full 16 ms delay before the next frame; the event-driven loop wakes
  the instant an event is posted, so the frame that follows an input arrives in
  ~1–2 ms.

## Notes

- The run measures the idle loop on the creation screen (a fresh temporary
  vault), so nothing is scheduled and the only wakeups are the scheduler's 1 Hz
  boundary plus the harness's own latency probes.
- `wakeups` can show a brief burst in the first idle window or two while the
  window manager settles a freshly created window; the median (the primary
  statistic) reflects the steady-state ~1 Hz cadence, and `idle_cpu` stayed at
  ~0 throughout because those wakes render nothing.
- Reproduce with the app built in release, `AUS_MEASURE=1` (and optionally
  `AUS_MEASURE_OUT`), then
  `python -m tools.measurement.event_loop_report --samples <file> …`.