# ST Master

A mastering clipper / limiter built around one control: **Balance** sweeps from clean brickwall limiting to pure
clipping, and the middle of the range keeps drums loud and punchy while sustained bass, vocals and chords stay clean.
Around it: a scrolling waveform with the gain reduction hanging from the top, a draggable threshold with Delta
listening, IN / GR / OUT meters, loudness readings (LUFS-I, LUFS-S, true peak, loudness range, dynamics), a streaming
Loudness Penalty preview, True Peak, oversampling up to 64x and dither with noise shaping. It is part of the ST family,
built on [st-shell](https://github.com/davidstokarski/st-shell): the same header, presets, A/B, undo (with a history
list) and design language as [ST Comp](https://github.com/davidstokarski/st-comp), [ST EQ](https://github.com/davidstokarski/st-eq),
[ST Sat](https://github.com/davidstokarski/st-sat), [ST DC](https://github.com/davidstokarski/st-dc) and
[ST Split](https://github.com/davidstokarski/st-split).

![ST Master](docs/screenshot.png)

**Download (macOS, Apple Silicon + Intel):**
[ST-Master-macOS.zip](https://github.com/davidstokarski/st-master/releases/latest/download/ST-Master-macOS.zip).
Copy `ST Master.vst3` to `~/Library/Audio/Plug-Ins/VST3/` and `ST Master.component` to `~/Library/Audio/Plug-Ins/Components/`.
The same folders in `/Library`, for every user of the Mac, work too.
The builds are ad-hoc signed. If macOS blocks them, run
`sudo find /Library/Audio/Plug-Ins ~/Library/Audio/Plug-Ins -name "ST Master.*" -exec xattr -dr com.apple.quarantine {} +`.
It asks for your Mac password, which stays invisible while you type.

**Download (Windows, 64-bit):**
[ST-Master-Windows.zip](https://github.com/davidstokarski/st-master/releases/latest/download/ST-Master-Windows.zip).
On Windows (64-bit, VST3), extract the zip and run `Install.cmd`, or copy `ST Master.vst3` to
`C:\Program Files\Common Files\VST3\`. The builds aren't code-signed yet: if Windows warns you, choose More info, then Run anyway.

**Download (Linux, 64-bit):**
[ST-Master-Linux.tar.gz](https://github.com/davidstokarski/st-master/releases/latest/download/ST-Master-Linux.tar.gz).
On Linux (64-bit Intel / AMD, VST3; Ubuntu 22.04, Debian 12, Fedora 36 or newer), extract the archive and run `./install.sh`,
or copy `ST Master.vst3` to `~/.vst3/`.

## Quick start

1. Put ST Master last on your master bus.
2. Set **Out** (bottom right) to your ceiling: -1.00 for streaming, -0.10 to -0.30 for CD or club. Turn on
   **True Peak** when inter-sample peaks must stay under it too.
3. Play the loudest part and drag the dotted **threshold** line down until red appears at the top of the waveform.
   With **1:1** off the track gets louder as you go; turn 1:1 on to judge the sound at the same level.
4. Move **Balance**: down for cleaner limiting, up for more punch and loudness. Rest the pointer on the threshold
   readout and click the headphones (**Delta**) to hear only what is being removed.

## How it works

Two gain computers feed one final smoothing stage, at the oversampled rate:

- a **lookahead limiter** (1.9 ms): sliding minimum of the needed gain reduction, a moving average over the same
  window (full depth exactly at the peak), then the short **Release**. Its reduction is split into a slow *sustain*
  part and a fast *transient* part, each with its own stereo link (**Sustain**, **Transients**, chained by default);
- a **clipper** on whatever still exceeds the threshold, per sample and per channel.

Their product passes through the **Smooth** window (sliding minimum + moving average again), so clipping is a very
short lookahead gain dip rather than a waveshaper, and every peak lands exactly on the threshold. **Balance** decides
how much the limiter does: up to 25 % it does everything (clean); from 25 to 50 % its detector is increasingly
low-passed (first order, ~20 kHz down to 7 kHz), so high-frequency peaks (snare crack, cymbals) are clipped and the
low end is limited; above 50 % a growing share of all the reduction goes to the clipper, until 100 % is pure clipping.

After the downsampling filters a short **ceiling guard** (1 ms lookahead, on sample peaks or on 4x-interpolated true
peaks) makes sure nothing passes the ceiling, then dither is the very last step. Latency is fixed for each
oversampling setting (6.1 ms with oversampling off at 48 kHz), so nothing moves when you change other settings.

## Controls

- **Threshold** (-30 to 0 dB): the dotted line. Drag it or its readout, Shift for fine, double-click the readout to
  type (4 = -4.00 dB), Cmd-click (Ctrl-click on Windows) to reset. **Delta** (headphones next to the readout): click to toggle, press and
  hold to listen while held, drag while holding to move the threshold.
- **Balance** (0 to 100 %, default 50), **Smooth** (0.083 to 3 ms), **Release** (0.10 to 0.40 ms),
  **Transients** and **Sustain** links (0 to 100 %, chained by default; click the chain to set them separately).
- Footer: **Oversampling** (off to 64x), **True Peak**, **Dither** (16 to 24 bit; noise shaping None, Basic,
  Optimized or Weighted; never above the ceiling; silent after half a second of digital silence), **DC** filter,
  **1:1** (no make-up: peaks land at threshold + Out), **EXT** (side-chain input drives the gain reduction),
  **Global Lock** (presets change only the sound controls and keep levels and output settings), **In**, **Out**,
  **Bypass** (click-free, latency aligned; the window dims and the loudness readings hold).
- Meters: IN, GR and OUT on the display's dB scale with held peaks; the OUT light stays lit after an over. Click a
  meter to reset it. The tab on the left of the meter panel opens the loudness readings; click a reading to restart
  the measurement.
- **Loudness Penalty**: how Spotify, Apple Music, YouTube, Tidal, Amazon Music, Deezer and SoundCloud will turn the
  track down (or up), and a click-to-preview at their playback level. Closing it ends the preview.
- Undo / redo in the header: rest the pointer on them to see the edit history and jump to any step.

![Loudness penalty](docs/penalty.png)

## Build

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSTMASTER_BUILD_TESTS=ON && cmake --build build
./build/tests/StMasterPluginTests_artefacts/Release/StMasterPluginTests                 # tests
./build/tests/StMasterPluginTests_artefacts/Release/StMasterPluginTests --snapshot out   # editor snapshots
auval -v aufx Stms StAu
```

Uses `../st-shell` when present (else fetches it) and JUCE from `../.st-deps`. Release: `scripts/release.sh`.

## License

Copyright © 2026 David Stokarski. ST Master is free software under the
[GNU Affero General Public License, version 3](LICENSE) (`AGPL-3.0-only`), and so is every version published before the
license was added. Use it, change it and share it: whoever gets a copy from you, changed or not, gets the same
license and the source code. There is no warranty.

The license does not cover the names "ST Master" and "Stokarski Studios" or the ST logo (its section 7e). Pass on unchanged
copies under them, but give a changed version a name and a logo of its own.

Built on [ST Shell](https://github.com/davidstokarski/st-shell) and [JUCE](https://juce.com) (both AGPL-3.0). All licenses of
parts by others:
[THIRD-PARTY-LICENSES.txt](https://github.com/davidstokarski/st-shell/blob/main/resources/licenses/THIRD-PARTY-LICENSES.txt).
