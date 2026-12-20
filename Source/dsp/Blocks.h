#pragma once
#include <st_shell/st_shell.h>
#include <bit>

namespace stmaster::dsp
{

/** Fast base-2 log / exp (about 1e-4 relative error): the gain computers run per sample at up to 64x. Plain arithmetic on
    the bits, so that a loop over samples does several at once. `x` > 0. */
inline float fastLog2 (float x) noexcept
{
    const auto bits = std::bit_cast<uint32_t> (x);
    const int e = (int) (bits >> 23) - 126;                                              // x = m * 2^e, m in [0.5, 1)
    const float m = std::bit_cast<float> ((bits & 0x007fffffu) | 0x3f000000u);
    const float t = 2.0f * m - 1.0f;       // [0, 1)
    // log2 (1 + t) on [0, 1): minimax-ish polynomial
    const float p = t * (1.4425449f + t * (-0.7181452f + t * (0.4575485f + t * (-0.2779042f + t * (0.1217970f + t * -0.0258411f)))));
    return (float) (e - 1) + p;
}

inline float fastExp2 (float x) noexcept
{
    x = x < -126.0f ? -126.0f : (x > 126.0f ? 126.0f : x);
    const float fi = std::floor (x);
    const float f = x - fi;
    const float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    return p * std::bit_cast<float> ((uint32_t) ((int) fi + 127) << 23);                  // p * 2^fi, exactly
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

    /** push() for a block (out may be in). */
    void process (const float* in, float* out, int num, int window) noexcept
    {
        if (num <= 0) return;
        // the same value all the time, as while there is nothing to hold down
        if (tail - head == 1u && val[head & mask] >= in[0] && allEqual (in, num))
        {
            val[head & mask] = in[0];
            n += (uint32_t) num;
            pos[head & mask] = n - 1u;
            std::fill (out, out + num, in[0]);
            return;
        }
        for (int i = 0; i < num; ++i) out[i] = push (in[i], window);
    }

    static bool allEqual (const float* x, int num) noexcept
    {
        const float first = x[0];
        int i = 0;
        for (; i + 16 <= num; i += 16)
        {
            int different = 0;
            for (int k = 0; k < 16; ++k) different |= (int) ! (x[i + k] >= first && x[i + k] <= first);
            if (different != 0) return false;
        }
        for (; i < num; ++i) if (! (x[i] >= first && x[i] <= first)) return false;
        return true;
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
        last = fill;
        same = (uint32_t) hist.size();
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
        if ((w & 0xffffu) == 0u) rebuild();
        return (float) (sum / window);
    }

    /** push() for a block (out may be in). */
    void process (const float* in, float* out, int num) noexcept
    {
        if (num <= 0) return;
        const bool constant = SlidingMin::allEqual (in, num);
        const bool goesOn = constant && juce::exactlyEqual (in[0], last);
        const bool settled = goesOn && same >= (uint32_t) window;   // what comes in is what goes out
        last = in[num - 1];
        same = goesOn ? juce::jmin (same + (uint32_t) num, 0x40000000u) : (constant ? (uint32_t) num : 0u);

        const int size = (int) mask + 1;
        for (int done = 0; done < num;)
        {
            // up to the end of the ring, for reading and for writing, and to the next rebuild
            const int at = (int) (w & mask), from = (int) ((w - (uint32_t) window) & mask);
            const int run = juce::jmin (num - done, size - at, juce::jmin (size - from, (int) (0x10000u - (w & 0xffffu))));
            float* to = hist.data() + at;
            const float* old = hist.data() + from;
            if (settled)
            {
                std::fill (to, to + run, last);
                w += (uint32_t) run;
                const bool due = (w & 0xffffu) == 0u;
                const float before = (float) (sum / window);
                if (due) rebuild();
                std::fill (out + done, out + done + run, before);
                if (due) out[done + run - 1] = (float) (sum / window);
            }
            else
            {
                double s = sum;
                const double wide = window;
                for (int i = 0; i < run; ++i)
                {
                    const float v = in[done + i];
                    s += (double) v - (double) old[i];
                    to[i] = v;
                    out[done + i] = (float) (s / wide);
                }
                sum = s;
                w += (uint32_t) run;
                if ((w & 0xffffu) == 0u) { rebuild(); out[done + run - 1] = (float) (sum / window); }
            }
            done += run;
        }
    }

private:
    void rebuild() noexcept
    {
        sum = 0.0;
        for (int i = 1; i <= window; ++i) sum += hist[(w - (uint32_t) i) & mask];
    }

    float last = 0.0f;          // the newest value, and for how many samples it has been coming in
    uint32_t same = 0;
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

    /** push() for a block (out may be in). */
    void process (const float* in, float* out, int num) noexcept
    {
        const int size = (int) mask + 1, d = (int) delay;
        for (int done = 0; done < num;)
        {
            const int at = (int) (w & mask), from = (int) ((w - delay) & mask);
            // up to the end of the ring, and no further than what has been written before
            const int run = juce::jmin (num - done, size - at, juce::jmin (size - from, d > 0 ? d : size, kPiece));
            float fresh[kPiece];
            std::copy (in + done, in + done + run, fresh);
            if (d == 0) std::copy (fresh, fresh + run, out + done);
            else        std::copy (buf.data() + from, buf.data() + from + run, out + done);
            std::copy (fresh, fresh + run, buf.data() + at);
            w += (uint32_t) run;
            done += run;
        }
    }

private:
    static constexpr int kPiece = 256;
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
            s = 0.0f;
            for (float c : ph) s += std::abs (c);
            mostGain = juce::jmax (mostGain, s * 1.0001f);
        }
        reset();
    }

    void reset() noexcept { hist.fill (0.0f); pos = 0; }

    /** For a block: out[i] = push (x[i]). `limit`: peaks up to this don't matter, so out may be anything from the sample's
        own level to the limit where that saves the work; pass a negative number to get them all. */
    void process (const float* x, float* out, int num, float limit = -1.0f) noexcept
    {
        constexpr int kPiece = 64;
        float line[kTaps - 1 + kPiece];
        for (int done = 0; done < num;)
        {
            const int n = juce::jmin (kPiece, num - done);
            const float* oldest = hist.data() + pos;                        // the last kTaps samples in a row
            std::copy (oldest + 1, oldest + kTaps, line);
            std::copy (x + done, x + done + n, line + kTaps - 1);
            const float* now = line + kTaps - 1;                            // now[i] = x[i], now[i - k] = k samples earlier
            float* o = out + done;
            for (int i = 0; i < n; ++i) o[i] = std::abs (now[i - kDelay]);
            if (st::dsp::peakOf (line, kTaps - 1 + n) * mostGain > limit)
                for (const auto& c : coeffs)
                {
                    float acc[kPiece] {};
                    for (int j = 0; j < kTaps; ++j)
                    {
                        const float g = c[(size_t) j];
                        const float* h = now - j;
                        for (int i = 0; i < n; ++i) acc[i] += g * h[i];
                    }
                    for (int i = 0; i < n; ++i) { const float a = std::abs (acc[i]); o[i] = o[i] > a ? o[i] : a; }
                }
            remember (line + n - 1);
            done += n;
        }
    }

    /** Only keeps the input, for when the peaks are asked for again. */
    void skip (const float* x, int num) noexcept
    {
        for (int i = juce::jmax (0, num - kTaps); i < num; ++i)
        {
            hist[(size_t) pos] = hist[(size_t) (pos + kTaps)] = x[i];
            pos = (pos + 1) % kTaps;
        }
    }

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
    /** The newest kTaps samples, oldest first. */
    void remember (const float* samples) noexcept
    {
        std::copy (samples, samples + kTaps, hist.begin());
        std::copy (samples, samples + kTaps, hist.begin() + kTaps);
        pos = 0;
    }

    float mostGain = 1.0f;   // no interpolated point is louder than this times the loudest sample around it
    std::array<std::array<float, kTaps>, kPhases> coeffs {};
    std::array<float, kTaps * 2> hist {};
    int pos = 0;
};

} // namespace stmaster::dsp
