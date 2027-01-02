# ST Master — guide for agents

ST Master is the mastering clipper / limiter of the ST family: one dynamics mode, a clip-to-limit blend set with one
Balance control, plus the output stage a master needs (ceiling, true peak, oversampling to 64x, dither, loudness
metering and a streaming Loudness Penalty preview). Built on the shared module in `../st-shell`
(https://github.com/davidstokarski/st-shell). Read the shell docs first:

- `../st-shell/CLAUDE.md`: non-negotiables (design, real-time safety, native menus, verification)
- `../st-shell/docs/DESIGN.md`, `../st-shell/docs/ARCHITECTURE.md`, `../st-shell/docs/EXAMPLES.md`
- `../st-sat` is the reference plugin; `../st-comp` has the closest display (level history + threshold line).

Plugin-specific notes:

- North star: one scrolling waveform across the window, gain reduction hanging from the top with labelled dips, the
  threshold readout + Delta on the left, a large centre dial (Threshold, ringed by the live gain reduction), a Balance
  knob that draws what happens to a peak, meters and loudness on the right, global keys in the footer. The family's silk
  style on graphite: warm white for what you set, purple for gain reduction (`Source/ui/Style.cpp::applyTheme`). Never
  mention other companies' products, presets or artwork, in code, comments, docs or tests.
- Parameters: `Source/Params.*` (IDs are permanent, never rename them). `getGlobalLockParameters()` is what presets
  leave alone while Global Lock is on (a uiState property, saved with the session); `getSessionParameters()` (EXT, Delta,
  Bypass) never comes from presets or A/B.
- DSP (`Source/dsp/`): `HybridPlus` is the dynamics core (limiter -> clipper -> Smooth window; see its header for the
  Balance mapping), `Output` holds the `CeilingGuard` (sample / true peak, constant latency) and `Dither`, `Loudness`
  the BS.1770 / Tech 3342 meter and the streaming services, `Engine` the whole path (input gain -> DC -> oversample ->
  HybridPlus -> downsample -> Delta taken -> make-up / Out -> guard -> Delta or not -> dither -> bypass -> preview gain) plus the
  `st::LevelHistory` the display reads. Changes of oversampling and lookahead re-prepare on the message thread
  (`StMasterProcessor::applyPendingChanges`); everything else is allocation-free.
- Lookahead (`lookahead_ms`, 0.1 to 10 ms): at 1.9 ms (the default), 3, 5 and 10 ms the sound must stay that of 0.2.8, to the bit. Those
  were the entries of its parameter `lookahead`, which stays for hosts that automate it and wins when it isn't at its first entry
  (`lookaheadOf`, `prepareState`). A value on the move waits until it rests: each time is another latency and a short gap.
  From 3 ms on the gain is held for twice the window (`HybridPlus::holdFor`): a plain longer window leaves 50 Hz at -21 dB (3 ms) and -30 dB (5 ms) of
  distortion 6 dB over the threshold, with the hold it is -34 and -110 dB, for at most 0.3 LU more.
- Delta is the input (after In and DC) minus the core's output, before the make-up: never louder than what came in. The guard's
  share is not in it. Released versions played it with the make-up; StateCompat's `withOldMakeUp` puts that back for the references.
- New parameters go after the two groups with a version hint above 1: StateCompat wants the released 18 first and unchanged.
- The core's behaviour was fitted to measurements (THD per frequency and Balance,
  burst attack / release, loudness and crest on music). Keep the tests in `testBalanceShape` passing when you tune it,
  and re-measure (`--render`, below) rather than guessing.
- UI: `Source/ui/Display.*` (waveform, threshold, Delta), `Source/ui/Meters.*` (IN / GR / OUT + loudness panel),
  `Source/ui/Panels.*` (Threshold dial, Balance and the glass panels, chain, footer, Dither and Loudness Penalty popovers), `Source/PluginEditor.*`.
  The wheel stays with the threshold line while the pointer rests, although the line moves away (`WaveDisplay::turnedOrOver`).
- Verify: `StMasterPluginTests` (ceiling at every balance / smooth / oversampling, true peak, latency per oversampling
  and lookahead, bypass / Delta nulls, 1:1, balance shape, links, dither, loudness against EBU cases, stress, state, Global Lock, CPU),
  `StMasterPluginTests --snapshot <dir>` (look at the PNGs), `auval -v aufx Stms StAu`.
  `StMasterPluginTests --render in.wav out.wav threshold=-6 balance=50 ...` renders a file latency-compensated for
  measurements. Website videos: `StMasterPluginTests --usecases <dir> [scene ...]` (`tests/UseCases.cpp`, on the shell's
  `st_shell/testing/st_video.h`): scenes loud-master, delta-listen, streaming-check, and reel (pointer-free; 4.3 s of it
  from 1.5 s is ST Master's segment of the website reel).
- Release: `scripts/release.sh`.
- Anything reusable belongs in st-shell, not here.
