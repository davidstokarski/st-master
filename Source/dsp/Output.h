#pragma once
#include "Blocks.h"

namespace stmaster::dsp
{

/** The last word on the ceiling, at the base rate after the oversampling filters (which can ring a little over it):
    a short lookahead limiter (1 ms window) on the sample peaks, or with True Peak on, on the inter-sample peaks
    (4x interpolation). Its latency is the same either way, so switching True Peak never moves the audio.

    It also delays an auxiliary signal by the same amount (the Delta signal, which it must not touch). */
class CeilingGuard
{
public:
    static constexpr float windowMs = 1.0f;
    /** True-peak target sits this far below the ceiling: interpolation on the meter side differs slightly. */
    static constexpr float truePeakMarginDb = 0.02f;

    void prepare (double sampleRate, int numChannels);
    void reset() noexcept;
    void resetAux() noexcept { for (auto& c : ch) c.auxDelay.reset(); }
    int getLatency() const noexcept { return win + TruePeakDetector::kDelay; }

    /** In place. `ceiling` linear; `active` false = pass through (still delayed). `aux` may be null. */
    void process (float* const* io, float* const* aux, int numChannels, int n, float ceiling, bool truePeak, bool active,
                  float* minGain) noexcept;

private:
    struct Channel
    {
        TruePeakDetector tp;
        Delay sampleDelay, outDelay, auxDelay;
        SlidingMin hold;
        MovingAverage avg;
    };
    std::array<Channel, 2> ch;
    int channels = 2, win = 48;
};

//==============================================================================
/** Dither to 16..24 bits with TPDF noise and optional noise shaping (error feedback):
    None (flat), Basic (first order), Optimized (5-tap psychoacoustic), Weighted (9-tap, quietest at low levels).
    Never takes a sample above the ceiling, and goes silent after half a second of digital silence. */
class Dither
{
public:
    enum class Shaping { none, basic, optimized, weighted };

    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* const* io, int numChannels, int n, int bits, Shaping, float ceiling) noexcept;

private:
    struct Channel { std::array<float, 24> err {}; int pos = 0; };
    std::array<Channel, 2> ch;
    uint32_t rng = 0x9e3779b9u;
    int silentFor = 0, silenceLimit = 24000;
    float nextRandom() noexcept;
};

} // namespace stmaster::dsp
