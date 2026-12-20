#include "Output.h"

namespace stmaster::dsp
{

void CeilingGuard::prepare (double sampleRate, int numChannels)
{
    channels = juce::jlimit (1, 2, numChannels);
    win = juce::jmax (2, juce::roundToInt (windowMs * 0.001 * sampleRate));
    for (auto& c : ch)
    {
        c.sampleDelay.prepare (TruePeakDetector::kDelay);
        c.sampleDelay.setDelay (TruePeakDetector::kDelay);
        c.outDelay.prepare (getLatency());
        c.outDelay.setDelay (getLatency());
        c.auxDelay.prepare (getLatency());
        c.auxDelay.setDelay (getLatency());
        c.hold.prepare (win + 1);
        c.avg.prepare (win + 1, 1.0f);
        c.avg.setWindow (win + 1);
    }
    reset();
}

void CeilingGuard::reset() noexcept
{
    for (auto& c : ch)
    {
        c.tp.reset();
        c.sampleDelay.reset();
        c.outDelay.reset();
        c.auxDelay.reset();
        c.hold.reset();
        c.avg.reset();
    }
}

void CeilingGuard::process (float* const* io, float* const* aux, int numChannels, int n, float ceiling, bool truePeak,
                            bool active, float* minGain) noexcept
{
    const int nc = juce::jlimit (1, channels, numChannels);
    const float target = truePeak ? ceiling * juce::Decibels::decibelsToGain (-truePeakMarginDb) : ceiling;

    constexpr int kPiece = 256;
    float g[kPiece];
    for (int c = 0; c < nc; ++c)
    {
        auto& s = ch[(size_t) c];
        float lowest = 1.0f;
        for (int done = 0; done < n; done += kPiece)
        {
            const int num = juce::jmin (kPiece, n - done);
            float* x = io[c] + done;
            // the level around x[i - kDelay]: the sample's own, or with the peaks between the samples
            if (truePeak && active)
            {
                s.sampleDelay.process (x, g, num);
                s.tp.process (x, g, num, target);
            }
            else
            {
                s.tp.skip (x, num);
                s.sampleDelay.process (x, g, num);
            }
            if (active)
                for (int i = 0; i < num; ++i)
                {
                    const float det = std::abs (g[i]), less = target / det;
                    g[i] = det > target ? less : 1.0f;
                }
            else std::fill (g, g + num, 1.0f);

            s.hold.process (g, g, num, win + 1);
            s.avg.process (g, g, num);
            s.outDelay.process (x, x, num);
            for (int i = 0; i < num; ++i)
            {
                x[i] *= g[i];
                lowest = g[i] < lowest ? g[i] : lowest;
            }
            if (aux != nullptr) s.auxDelay.process (aux[c] + done, aux[c] + done, num);
        }
        minGain[c] = lowest;
    }
}

//==============================================================================
void Dither::prepare (double sampleRate)
{
    silenceLimit = juce::roundToInt (0.5 * sampleRate);
    reset();
}

void Dither::reset() noexcept
{
    for (auto& c : ch) { c.err.fill (0.0f); c.pos = 0; }
    silentFor = 0;
}

float Dither::nextRandom() noexcept
{
    // xorshift32 -> uniform in [-0.5, 0.5)
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float) (rng >> 8) * (1.0f / 16777216.0f) - 0.5f;
}

void Dither::process (float* const* io, int numChannels, int n, int bits, Shaping shaping, float ceiling) noexcept
{
    if (bits <= 0) return;
    const int nc = juce::jlimit (1, 2, numChannels);

    // error-feedback filters (designed at 44.1 kHz; still push the noise up at higher rates)
    static constexpr float basic[] = { 1.0f };
    static constexpr float optimized[] = { 2.033f, -2.165f, 1.959f, -1.590f, 0.6149f };                                   // Lipshitz E-weighted
    static constexpr float weighted[] = { 2.412f, -3.370f, 3.937f, -4.174f, 3.353f, -2.205f, 1.281f, -0.569f, 0.0847f }; // Wannamaker F-weighted
    const float* h = nullptr;
    int taps = 0;
    switch (shaping)
    {
        case Shaping::basic:     h = basic;     taps = 1; break;
        case Shaping::optimized: h = optimized; taps = 5; break;
        case Shaping::weighted:  h = weighted;  taps = 9; break;
        case Shaping::none:      break;
    }

    const float scale = (float) (1 << (bits - 1));   // full scale = 2^(bits-1) steps
    const float lsb = 1.0f / scale;
    const float top = std::floor (ceiling * scale) * lsb;   // the highest step at or below the ceiling

    for (int i = 0; i < n; ++i)
    {
        bool silent = true;
        for (int c = 0; c < nc; ++c) silent &= io[c][i] == 0.0f;
        silentFor = silent ? juce::jmin (silentFor + 1, silenceLimit) : 0;
        if (silentFor >= silenceLimit)
        {
            for (int c = 0; c < nc; ++c) { ch[(size_t) c].err.fill (0.0f); io[c][i] = 0.0f; }
            continue;
        }

        for (int c = 0; c < nc; ++c)
        {
            auto& s = ch[(size_t) c];
            float shaped = 0.0f;
            const float* newest = s.err.data() + s.pos + 11;   // the errors are kept twice, 12 apart: no wrapping here
            for (int k = 0; k < taps; ++k)
                shaped += h[k] * newest[-k];
            const float v = io[c][i] * scale - shaped;
            const float tpdf = nextRandom() + nextRandom();
            float q = std::round (v + tpdf);
            float out = juce::jlimit (-top, top, q * lsb);
            // keep the shaping loop stable when the output is limited
            const float e = juce::jlimit (-4.0f, 4.0f, out * scale - v);
            s.err[(size_t) s.pos] = s.err[(size_t) s.pos + 12] = e;
            s.pos = s.pos + 1 < 12 ? s.pos + 1 : 0;
            io[c][i] = out;
        }
    }
}

} // namespace stmaster::dsp
