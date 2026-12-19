# State fixtures

Saved by the **released** ST Master 0.1.0: `capture/` was built with the source of the tag `v0.1.0` (st-shell `2a8a990`). Never
regenerate them with new code: they stand for the sessions people already have. `../StateCompat.cpp` loads them
(`StMasterPluginTests --state-compat`, also part of the normal run).

The last version with the old look (`a35fe6f`, st-shell `7c03f80`) gave the same files, byte for byte, so there is one set.

| File | What |
|---|---|
| `sessions-0.1.0.zip` | `<session>.state`: the bytes of `getStateInformation`, which VST3 and AU hosts store; `user.stpreset`: a user preset |
| `released-params.csv` | every parameter: index, ID, name, unit, group, range, default, steps, version hint, host ID, texts, the texts typed back in, choices |
| `released-values.csv` | per session what 0.1.0 had after loading it: latency, preset name, a hash of the parameters saved again, every value as `normalised\|plain`. `<session>+editor`: loaded with the window open, where that changes something (the chain makes Sustain follow if it is on with two different values) |
| `released-presets.csv` | factory presets: index, name, category and every value that isn't the default |
| `released-renders.csv.gz` | the reference sound: latency, then a hash for each of the 64 blocks |
| `released-renders.f32.gz` | 4 pieces of each render as raw floats, left then right, for other CPUs |

The sessions and the test signal are made in `../StateCompatShared.h`: defaults, everything away from its default, seven points
of every range, chained / loose Transients and Sustain, Balance, every oversampling, dither and noise shaping, 1:1, Delta, Bypass,
EXT, presets with and without Global Lock, A / B, undo, window settings. A / B's other side and the undo history are not part of a
session: the session holds the active side, and loading starts at side A with nothing to undo. So those two are done again from
a loaded session.

## Exact or with a tolerance

- Optimised arm64 Mac builds (the references' own arithmetic): loaded values and every block of sound must be identical.
  Values that went through a second save or a preset may be off by 2e-7, because 0.1.0's are too (sessions hold plain values).
  With `dist/ST Master 0.1.0` there, the test also loads that AU and compares both exactly: what they save, sessions of the new
  build in the old one, the references and 28 random settings.
- Other builds (Intel, Windows, Debug): values 1e-6; sound -90 dB RMS, or -60 dB with dither on (there the last bit of a sample can
  decide a whole step of 16 bit). The same code built for arm64 without fused multiply-add, which is how those round, is
  -119 dB off or better without dither and -68 dB (16 bit with noise shaping) to -128 dB with it.

If a new compiler breaks "identical" in *every* render, `default` included, build the tag `v0.1.0` with that compiler: if it
differs in the same way, the sound engine hasn't changed.

## A new release

    cmake -S tests/fixtures/capture -B <dir> -G Ninja -DCMAKE_BUILD_TYPE=Release -DRELEASED_DIR=<its source> -DST_SHELL_DIR=<st-shell of that time> -DST_COPY_AFTER_BUILD=OFF
    cmake --build <dir> --target capture
    CFFIXED_USER_HOME=<empty folder> <dir>/capture_artefacts/Release/capture <outdir>

Nothing gets installed. If its files differ from these, keep both: old sessions stay old.
