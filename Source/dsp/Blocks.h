#pragma once
#include <st_shell/st_shell.h>

namespace stmaster::dsp
{

/** Fast base-2 log / exp (about 1e-4 relative error): the gain computers run per sample at up to 64x. */
inline float fastLog2 (float x) noexcept
{
    int e;
    const float m = std::frexp (x, &e);   // x = m * 2^e, m in [0.5, 1)
    const float t = 2.0f * m - 1.0f;       // [0, 1)
    // log2 (1 + t) on [0, 1): minimax-ish polynomial
    const float p = t * (1.4425449f + t * (-0.7181452f + t * (0.4575485f + t * (-0.2779042f + t * (0.1217970f + t * -0.0258411f)))));
    return (float) (e - 1) + p;
}

inline float fastExp2 (float x) noexcept
{
    x = juce::jlimit (-126.0f, 126.0f, x);
    const float fi = std::floor (x);
    const float f = x - fi;
    const float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    return std::ldexp (p, (int) fi);
}

inline float fastGainToDb (float g) noexcept { return 6.0205999f * fastLog2 (g); }
inline float fastDbToGain (float db) noexcept { return fastExp2 (db * 0.16609640f); }

//==============================================================================
/** Minimum of the last `window` samples (monotonic deque in a ring): O(1) amortised per sample.
    The window may change between calls (shrinking is exact; growing can't bring back values already dropped). */
class SlidingMin
{
public:
    void prepare (int maxWindow)
    {
        int size = 4;
        while (size < maxWindow + 4) size <<= 1;
        mask = (uint32_t) size - 1u;
        val.assign ((size_t) size, 0.0f);
        pos.assign ((size_t) size, 0u);
        reset();
    }
    void reset() noexcept { head = tail = 0; n = 0; }

    float push (float v, int window) noexcept
    {
        while (tail != head && val[(tail - 1u) & mask] >= v) --tail;
        val[tail & mask] = v;
        pos[tail & mask] = n;
        ++tail;
        const uint32_t w = (uint32_t) juce::jmax (1, window);
        while (n - pos[head & mask] >= w) ++head;
        ++n;
        return val[head & mask];
    }

private:
    std::vector<float> val;
    std::vector<uint32_t> pos;
    uint32_t head = 0, tail = 0, n = 0, mask = 0;
};

//==============================================================================
/** Mean of the last `window` samples (running sum in double, rebuilt when the window changes). */
class MovingAverage
{
public:
    void prepare (int maxWindow, float initial)
    {
        int size = 4;
        while (size < maxWindow + 4) size <<= 1;
        mask = (uint32_t) size - 1u;
        hist.assign ((size_t) size, initial);
        maxW = maxWindow;
        fill = initial;
        setWindow (juce::jmax (1, window));
        reset();
    }
    void reset() noexcept
    {
        std::fill (hist.begin(), hist.end(), fill);
        sum = (double) fill * window;
        w = 0;
    }
    void setWindow (int newWindow) noexcept
    {
        newWindow = juce::jlimit (1, juce::jmax (1, maxW), newWindow);
        if (newWindow == window) return;
        window = newWindow;
        sum = 0.0;
        for (int i = 1; i <= window; ++i) sum += hist[(w - (uint32_t) i) & mask];
    }
    int getWindow() const noexcept { return window; }

    float push (float v) noexcept
    {
        sum += (double) v - (double) hist[(w - (uint32_t) window) & mask];
        hist[w & mask] = v;
        ++w;
        // the running sum drifts by rounding: rebuild it now and then (cheap, rare)
        if ((w & 0xffffu) == 0u) { sum = 0.0; for (int i = 1; i <= window; ++i) sum += hist[(w - (uint32_t) i) & mask]; }
        return (float) (sum / window);
    }

private:
    std::vector<float> hist;
    double sum = 0.0;
    uint32_t w = 0, mask = 0;
    int window = 1, maxW = 1;
    float fill = 0.0f;
};

//==============================================================================
/** Single-channel delay with a delay that may change at block boundaries (no interpolation). */
class Delay
{
public:
    void prepare (int maxDelay)
    {
        int size = 4;
        while (size < maxDelay + 4) size <<= 1;
        mask = (uint32_t) size - 1u;
        buf.assign ((size_t) size, 0.0f);
        maxD = maxDelay;
        w = 0;
    }
    void reset (float v = 0.0f) noexcept { std::fill (buf.begin(), buf.end(), v); w = 0; }
    void setDelay (int d) noexcept { delay = (uint32_t) juce::jlimit (0, maxD, d); }
    int getDelay() const noexcept { return (int) delay; }
    float push (float v) noexcept
    {
        buf[w & mask] = v;
        const float out = buf[(w - delay) & mask];
        ++w;
        return out;
    }

private:
    std::vector<float> buf;
    uint32_t w = 0, mask = 0, delay = 0;
    int maxD = 0;
};

//==============================================================================
/** 4x polyphase interpolator for inter-sample (true) peak estimation (windowed sinc, 12 taps per phase, as in
    ITU-R BS.1770 Annex 2). Returns the largest magnitude of the four interpolated points around the sample
    `kDelay` samples ago (including that sample itself). */
class TruePeakDetector
{
public:
    static constexpr int kTaps = 12, kPhases = 4, kDelay = kTaps / 2;

    TruePeakDetector()
    {
        // h[k] for k = 0..47 at 4x: sinc ((k - 23.5) / 4) * Kaiser-ish window; phase p uses h[4j + p]
        const int len = kTaps * kPhases;
        for (int k = 0; k < len; ++k)
        {
            const double t = ((double) k - (len - 1) * 0.5) / kPhases;
            const double sinc = std::abs (t) < 1.0e-9 ? 1.0 : std::sin (juce::MathConstants<double>::pi * t) / (juce::MathConstants<double>::pi * t);
            const double x = 2.0 * k / (len - 1) - 1.0;
            const double win = juce::dsp::SpecialFunctions::besselI0 (8.0 * std::sqrt (juce::jmax (0.0, 1.0 - x * x)))
                             / juce::dsp::SpecialFunctions::besselI0 (8.0);
            coeffs[(size_t) (k % kPhases)][(size_t) (k / kPhases)] = (float) (sinc * win);
        }
        // unity DC gain per phase
        for (auto& ph : coeffs)
        {
            float s = 0.0f;
            for (float c : ph) s += c;
            for (float& c : ph) c /= s;
        }
        reset();
    }

    void reset() noexcept { hist.fill (0.0f); pos = 0; }

    float push (float x) noexcept
    {
        hist[(size_t) pos] = x;
        hist[(size_t) (pos + kTaps)] = x;
        pos = (pos + 1) % kTaps;
        float peak = std::abs (hist[(size_t) ((pos + kTaps - 1 - kDelay) % kTaps)]);
        const float* h = hist.data() + pos;   // oldest first
        for (int p = 0; p < kPhases; ++p)
        {
            float acc = 0.0f;
            const auto& c = coeffs[(size_t) p];
            for (int j = 0; j < kTaps; ++j) acc += c[(size_t) j] * h[kTaps - 1 - j];
            peak = juce::jmax (peak, std::abs (acc));
        }
        return peak;
    }

private:
    std::array<std::array<float, kTaps>, kPhases> coeffs {};
    std::array<float, kTaps * 2> hist {};
    int pos = 0;
};

} // namespace stmaster::dsp
