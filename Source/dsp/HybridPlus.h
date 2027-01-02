#pragma once
#include "Blocks.h"

namespace stmaster::dsp
{

struct HybridSettings
{
    float thresholdDb = 0.0f;   // -30..0
    float balance = 0.5f;       // 0 = pure limiting .. 1 = pure clipping
    float smoothMs = 0.083f;    // clip lookahead / gain smoothing window
    float releaseMs = 0.16f;    // limiter release
    float transientLink = 0.0f; // 0..1, stereo link of the limiter's fast part
    float sustainLink = 0.0f;   // 0..1, stereo link of the limiter's slow part

    ST_EQUAL_IF_ALL_MEMBERS_ARE (HybridSettings)
};

/** ST Master's dynamics core: a clip-to-limit blend (one Balance control) that holds every sample at or below the
    threshold. It runs at the (over)sampled rate.

    Two gain computers feed one final smoothing stage:

    1. A lookahead limiter: sliding minimum of the required gain reduction over the hold, a moving average over the
       lookahead window (the gain reaches full depth exactly at the peak, with an even ramp either side), then a short
       one-pole release. Its gain reduction is split into a slow "sustain" part and a fast "transient" part, each with
       its own stereo link.
    2. A clipper on what the limiter left over: per sample, whatever still exceeds the threshold.

    Their product goes through the Smooth window (sliding minimum + moving average again), so clipping becomes a short
    lookahead gain dip rather than a waveshaper, and every peak lands exactly on the threshold.

    Balance decides how much of the work the limiter does (fitted to listening and measurements):
    - 0..25 %: the limiter sees the full signal: clean limiting, the clipper only catches what's left.
    - 25..50 %: the limiter's detector is low-passed (a first-order filter falling from ~20 kHz to 7 kHz), so the
      limiter ignores the high-frequency part of peaks and the clipper takes it: crisp transients, clean low end.
    - 50..100 %: the limiter takes only (1 - (b - 0.5) / 0.5) of the remaining reduction (in dB): at 100 % pure
      clipping.

    The limiter's gain recovers within a half-wave of the bass, which is distortion, unless the hold reaches from one
    crest to the next: with the shortest lookahead it does so from 263 Hz up. The longer ones hold twice their window
    (the hold costs no latency): steady down to 83, 50 and 25 Hz.

    Latency = lookahead + the largest smooth window (both fixed, in samples at the processing rate). */
class HybridPlus
{
public:
    struct Lookahead { float windowMs, holdMs; };
    static constexpr std::array<Lookahead, 4> lookaheads { { { 1.9f, 1.9f }, { 3.0f, 6.0f }, { 5.0f, 10.0f }, { 10.0f, 20.0f } } };
    /** The latency with one of `lookaheads`, in base-rate samples. */
    static int latencyFor (double baseRate, int lookahead) noexcept { return samplesFor (lookaheads[(size_t) lookahead].windowMs, baseRate) + samplesFor (smoothMaxMs, baseRate); }

    /** `factor`: integer oversampling factor; windows are factor * (base-rate samples), so the latency in base samples is
        an integer at every factor. `lookahead`: index into `lookaheads`. Takes the settings back to their defaults. */
    void prepare (double baseRate, int factor, int numChannels, int lookahead = 0);
    void reset() noexcept;
    void setSettings (const HybridSettings&) noexcept;

    /** Processes `main` in place, detecting on `key` (may equal `main`). n samples at the processing rate.
        `minGain` receives the smallest gain applied per channel (for meters). */
    void process (float* const* main, const float* const* key, int numChannels, int n, float* minGain) noexcept;

    /** Latency at the processing rate, and in base-rate samples. */
    int getLatency() const noexcept { return limW + smoothMaxW; }
    int getBaseLatency() const noexcept { return getLatency() / juce::jmax (1, factor); }

    /** The balance mapping (exposed for tests). */
    static float detectorBlend (float balance) noexcept { return juce::jlimit (0.0f, 1.0f, (balance - 0.25f) / 0.05f); }
    static float detectorCutoff (float balance) noexcept
    {
        return balance >= 0.5f ? 7000.0f : 7000.0f * std::pow (20000.0f / 7000.0f, juce::jlimit (0.0f, 1.0f, (0.5f - balance) / 0.25f));
    }
    static float clipShare (float balance) noexcept { return juce::jlimit (0.0f, 1.0f, (balance - 0.5f) / 0.5f); }

private:
    static constexpr int kPiece = 256;   // samples worked on at once
    static constexpr float smoothMaxMs = 3.0f;
    static int samplesFor (float ms, double sampleRate) noexcept { return juce::jmax (1, juce::roundToInt (ms * 0.001 * sampleRate)); }
    void processPiece (float* const* main, const float* const* key, int numChannels, int n, float* minGain) noexcept;

    struct Channel
    {
        SlidingMin limHold, finalHold;
        MovingAverage limAvg, finalAvg;
        Delay keyDelay, mainDelay, gainDelay;
        float lp = 0.0f, env = 0.0f, sustain = 0.0f;
    };
    std::array<Channel, 2> ch;
    int channels = 2, factor = 1;
    double rate = 48000.0;
    int limW = 96, holdW = 96, smoothW = 4, smoothMaxW = 144;

    // derived settings
    float tLin = 1.0f, tDb = 0.0f, blend = 0.0f, lpCoef = 1.0f, limShare = 1.0f, relCoef = 0.0f, susCoef = 0.0f;
    float linkT = 0.0f, linkS = 0.0f;
};

} // namespace stmaster::dsp
