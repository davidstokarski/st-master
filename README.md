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
3. Play the loudest part and drag the **threshold** line down until purple appears at the top of the waveform.
   With **1:1** off the track gets louder as you go; turn 1:1 on to judge the sound at the same level.
4. Move **Balance**: down for cleaner limiting, up for more punch and loudness. Click **Delta** beside the threshold
   readout to hear only what is being removed.
5. If the bass gets rough when you push it, raise **Lookahead** (bottom left).

## How it works

Two gain computers feed one final smoothing stage, at the oversampled rate:

- a **lookahead limiter** (**Lookahead**, 0.1 to 10 ms): sliding minimum of the needed gain reduction, a moving average
  over the window (full depth exactly at the peak), then the short **Release**. Its reduction is split into a slow
  *sustain* part and a fast *transient* part, each with its own stereo link (**Sustain**, **Transients**, chained by
  default);
- a **clipper** on whatever still exceeds the threshold, per sample and per channel.

Their product passes through the **Smooth** window (sliding minimum + moving average again), so clipping is a very
short lookahead gain dip rather than a waveshaper, and every peak lands exactly on the threshold. **Balance** decides
how much the limiter does: up to 25 % it does everything (clean); from 25 to 50 % its detector is increasingly
low-passed (first order, ~20 kHz down to 7 kHz), so high-frequency peaks (snare crack, cymbals) are clipped and the
low end is limited; above 50 % a growing share of all the reduction goes to the clipper, until 100 % is pure clipping.

A limiter distorts bass when its gain recovers between one crest of the wave and the next, which are 10 ms apart at
50 Hz. With 1.9 ms it does; from 3 ms on the gain is held for twice the window before it recovers, so it stays still
down to about 80 Hz (3 ms), 50 Hz (5 ms) and 25 Hz (10 ms). Times in between do what you would expect. Distortion of a sine 6 dB over the threshold, at Balance
50 % (at 0 % it is the same or lower):

| Lookahead | 41 Hz | 50 Hz | 100 Hz |
|---|---|---|---|
| 1.9 ms (the default) | -17 dB | -18 dB | -25 dB |
| 3 ms | -28 dB | -34 dB | -95 dB |
| 5 ms | -54 dB | -110 dB | -95 dB |
| 10 ms | -115 dB | -110 dB | -95 dB |

The price is latency and a little loudness: in a made-up mix with a loud bass, 6 dB over the threshold, 0.1, 0.3 and 0.4 LU.
What the clipper takes stays distortion, so it does less above Balance 50 % and nothing at 100 %.

After the downsampling filters a short **ceiling guard** (1 ms lookahead, on sample peaks or on 4x-interpolated true
peaks) makes sure nothing passes the ceiling, then dither is the very last step. Latency only depends on oversampling and
Lookahead (6.0 ms with oversampling off and 1.9 ms of Lookahead at 48 kHz; with 0.1 ms it is 1.8 ms less, with 10 ms 8.1 ms more), so nothing moves
when you change other settings.

## Controls

- **Threshold** (-30 to 0 dB): the line across the display, or its readout. Anywhere along it: drag, Shift for fine, the wheel
  (0.2 dB a notch), double-click to type (4 = -4.00 dB), Cmd-click (Ctrl-click on Windows and Linux) or Alt-click to reset,
  right-click for its menu.
- **Delta** (next to the readout): click to toggle, press and hold to listen while held, drag while holding to move the
  threshold. It plays what the limiter and the clipper take away, as loud as it was in the input (after **In**): without the
  threshold's make-up gain and **Out**, so it is the same with 1:1 on or off. What True Peak and the ceiling guard trim at the
  very end is not in it.
  Presets and A/B leave Delta and Bypass as they are, with or without Global Lock, and Bypass wins over Delta.
- **Balance** (0 to 100 %, default 50), **Smooth** (0.083 to 3 ms), **Release** (0.10 to 0.40 ms),
  **Transients** and **Sustain** links (0 to 100 %, chained by default; click the chain to set them separately).
- Footer: **Oversampling** (off to 64x) and **Lookahead** of the limiter (0.1 to 10 ms, default 1.9: longer = cleaner bass). Drag
  Lookahead or double-click to type it; it takes effect when the value rests, with a very short gap in the sound. Its right-click
  menu has 1.9, 3, 5 and 10 ms. Both are out of the wheel's reach because they change the latency. **True Peak**, **Dither** (16 to 24 bit; noise shaping None, Basic,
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
