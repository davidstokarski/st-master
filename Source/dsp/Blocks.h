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

/** Exact 4-wide SIMD matches for fastLog2 / fastExp2 above (same polynomials, zero audio change). */
inline st::dsp::Float4 fastLog2_4 (st::dsp::Float4 x) noexcept
{
    using namespace st::dsp;
   #if defined (__aarch64__) || defined (__ARM_NEON)
    const uint32x4_t bits = vreinterpretq_u32_f32 ((float32x4_t) x);
    const int32x4_t e = vsubq_s32 (vreinterpretq_s32_u32 (vshrq_n_u32 (bits, 23)), vdupq_n_s32 (127));
    const Float4 m = (Float4) vreinterpretq_f32_u32 (vorrq_u32 (vandq_u32 (bits, vdupq_n_u32 (0x007fffffu)), vdupq_n_u32 (0x3f000000u)));
    const Float4 ef = (Float4) vcvtq_f32_s32 (e);
   #elif defined (__SSE2__) || defined (ST_SIMD_SSE2)
   #if defined (ST_SIMD_SSE2)
    const __m128i bits = _mm_castps_si128 (x.v);
    const __m128i e = _mm_sub_epi32 (_mm_srli_epi32 (bits, 23), _mm_set1_epi32 (127));
    const Float4 m (_mm_castsi128_ps (_mm_or_si128 (_mm_and_si128 (bits, _mm_set1_epi32 (0x007fffff)), _mm_set1_epi32 (0x3f000000))));
    const Float4 ef (_mm_cvtepi32_ps (e));
   #else
    const __m128i bits = _mm_castps_si128 ((__m128) x);
    const __m128i e = _mm_sub_epi32 (_mm_srli_epi32 (bits, 23), _mm_set1_epi32 (127));
    const Float4 m = (Float4) _mm_castsi128_ps (_mm_or_si128 (_mm_and_si128 (bits, _mm_set1_epi32 (0x007fffff)), _mm_set1_epi32 (0x3f000000)));
    const Float4 ef = (Float4) _mm_cvtepi32_ps (e);
   #endif
   #else
    return Float4 { { fastLog2 (lane (x, 0)), fastLog2 (lane (x, 1)), fastLog2 (lane (x, 2)), fastLog2 (lane (x, 3)) } };
   #endif
   #if defined (__aarch64__) || defined (__ARM_NEON) || defined (__SSE2__) || defined (ST_SIMD_SSE2)
    const Float4 t = four (2.0f) * m - four (1.0f);
    const Float4 p = t * (four (1.4425449f) + t * (four (-0.7181452f) + t * (four (0.4575485f)
                   + t * (four (-0.2779042f) + t * (four (0.1217970f) + t * four (-0.0258411f))))));
    return ef + p;
   #endif
}

inline st::dsp::Float4 fastExp2_4 (st::dsp::Float4 x) noexcept
{
    using namespace st::dsp;
    x = larger (smaller (x, four (126.0f)), four (-126.0f));
   #if defined (__aarch64__)
    const float32x4_t vfi = vrndmq_f32 ((float32x4_t) x);
    const Float4 fi = (Float4) vfi;
    const Float4 f = x - fi;
    const Float4 p = four (1.0f) + f * (four (0.6931472f) + f * (four (0.2402265f)
                   + f * (four (0.0555041f) + f * (four (0.0096181f) + f * four (0.0013334f)))));
    const int32x4_t ei = vaddq_s32 (vcvtq_s32_f32 (vfi), vdupq_n_s32 (127));
    const Float4 pow2 = (Float4) vreinterpretq_f32_u32 (vshlq_n_u32 (vreinterpretq_u32_s32 (ei), 23));
    return p * pow2;
   #else
    float tmp[4];
    store4 (tmp, x);
    tmp[0] = fastExp2 (tmp[0]); tmp[1] = fastExp2 (tmp[1]);
    tmp[2] = fastExp2 (tmp[2]); tmp[3] = fastExp2 (tmp[3]);
    return load4 (tmp);
   #endif
}

inline st::dsp::Float4 fastGainToDb4 (st::dsp::Float4 g) noexcept { return st::dsp::four (6.0205999f) * fastLog2_4 (g); }
inline st::dsp::Float4 fastDbToGain4 (st::dsp::Float4 db) noexcept { return fastExp2_4 (db * st::dsp::four (0.16609640f)); }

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
        float* vp = val.data();
        uint32_t* pp = pos.data();
        uint32_t h = head, t = tail, cur = n;
        const uint32_t m = mask;
        const uint32_t w = (uint32_t) juce::jmax (1, window);
        for (int i = 0; i < num; ++i)
        {
            const float v = in[i];
            while (t != h && vp[(t - 1u) & m] >= v) --t;
            vp[t & m] = v;
            pp[t & m] = cur;
            ++t;
            while (cur - pp[h & m] >= w) ++h;
            ++cur;
            out[i] = vp[h & m];
        }
        head = h; tail = t; n = cur;
    }

    bool isSingleWithValue (float v) const noexcept
    {
        return tail - head == 1u && juce::exactlyEqual (val[head & mask], v);
    }

    static bool allEqual (const float* x, int num) noexcept
    {
        if (num <= 1) return true;
        const float first = x[0];
        if (! (x[1] >= first && x[1] <= first)) return false;
        int i = 2;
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
        invWindow = 1.0 / (double) window;
        sum = 0.0;
        for (int i = 1; i <= window; ++i) sum += hist[(w - (uint32_t) i) & mask];
    }
    int getWindow() const noexcept { return window; }
    bool isSettledAt (float v) const noexcept { return same >= (uint32_t) window && juce::exactlyEqual (last, v); }

    float push (float v) noexcept
    {
        sum += (double) v - (double) hist[(w - (uint32_t) window) & mask];
        hist[w & mask] = v;
        ++w;
        // the running sum drifts by rounding: rebuild it now and then (cheap, rare)
        if ((w & 0xffffu) == 0u) rebuild();
        return (float) (sum * invWindow);
    }

    /** push() for a block (out may be in). Returns true iff the entire output block is constant `last`. */
    bool process (const float* in, float* out, int num) noexcept
    {
        if (num <= 0) return false;
        const bool constant = SlidingMin::allEqual (in, num);
        const bool goesOn = constant && juce::exactlyEqual (in[0], last);
        const bool settled = goesOn && same >= (uint32_t) window;   // what comes in is what goes out
        const uint32_t prevSame = same;
        last = in[num - 1];
        same = goesOn ? juce::jmin (same + (uint32_t) num, 0x40000000u) : (constant ? (uint32_t) num : 0u);

        const int size = (int) mask + 1;
        if (settled && prevSame >= (uint32_t) size)
        {
            w += (uint32_t) num;
            sum = (double) last * (double) window;
            std::fill (out, out + num, last);
            return true;
        }
        const double invW = invWindow;
        for (int done = 0; done < num;)
        {
            const int at = (int) (w & mask), from = (int) ((w - (uint32_t) window) & mask);
            const int run = juce::jmin (num - done, size - at, juce::jmin (size - from, (int) (0x10000u - (w & 0xffffu))));
            float* to = hist.data() + at;
            const float* old = hist.data() + from;
            if (settled)
            {
                std::fill (to, to + run, last);
                w += (uint32_t) run;
                const bool due = (w & 0xffffu) == 0u;
                const float before = (float) (sum * invW);
                if (due) rebuild();
                std::fill (out + done, out + done + run, before);
                if (due) out[done + run - 1] = (float) (sum * invW);
            }
            else
            {
                double s = sum;
                const float* src = in + done;
                float* dst = out + done;
                int i = 0;
                for (; i + 4 <= run; i += 4)
                {
                    const float v0 = src[i], v1 = src[i + 1], v2 = src[i + 2], v3 = src[i + 3];
                    const float o0 = old[i], o1 = old[i + 1], o2 = old[i + 2], o3 = old[i + 3];
                    to[i] = v0; to[i + 1] = v1; to[i + 2] = v2; to[i + 3] = v3;
                    const double s0 = s  + ((double) v0 - (double) o0);
                    const double s1 = s0 + ((double) v1 - (double) o1);
                    const double s2 = s1 + ((double) v2 - (double) o2);
                    const double s3 = s2 + ((double) v3 - (double) o3);
                    s = s3;
                    dst[i]     = (float) (s0 * invW);
                    dst[i + 1] = (float) (s1 * invW);
                    dst[i + 2] = (float) (s2 * invW);
                    dst[i + 3] = (float) (s3 * invW);
                }
                for (; i < run; ++i)
                {
                    const float v = src[i];
                    s += (double) v - (double) old[i];
                    to[i] = v;
                    dst[i] = (float) (s * invW);
                }
                sum = s;
                w += (uint32_t) run;
                if ((w & 0xffffu) == 0u) { rebuild(); out[done + run - 1] = (float) (sum * invW); }
            }
            done += run;
        }
        return settled;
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
    double sum = 0.0, invWindow = 1.0;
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
        while (size < maxDelay + kPiece) size <<= 1;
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

    /** Write `in[0..num)` into the ring buffer without producing output. */
    void pushOnly (const float* in, int num) noexcept
    {
        const int size = (int) mask + 1;
        const int keep = juce::jmin (num, size);
        const float* src = in + (num - keep);
        w += (uint32_t) (num - keep);
        for (int done = 0; done < keep;)
        {
            const int at = (int) (w & mask);
            const int run = juce::jmin (keep - done, size - at);
            std::memcpy (buf.data() + at, src + done, (size_t) run * sizeof (float));
            w += (uint32_t) run;
            done += run;
        }
    }

    /** push() for a block (out may be in). */
    void process (const float* in, float* out, int num) noexcept
    {
        if (num <= 0) return;
        const int size = (int) mask + 1, d = (int) delay;
        if (d == 0)
        {
            if (in != out) std::memcpy (out, in, (size_t) num * sizeof (float));
            pushOnly (in, num);
            return;
        }
        if (in != out)
        {
            const int fromBuf = juce::jmin (num, d);
            uint32_t rd = w - delay;
            for (int done = 0; done < fromBuf;)
            {
                const int from = (int) (rd & mask);
                const int run = juce::jmin (fromBuf - done, size - from);
                std::memcpy (out + done, buf.data() + from, (size_t) run * sizeof (float));
                rd += (uint32_t) run;
                done += run;
            }
            if (num > d)
                std::memcpy (out + d, in, (size_t) (num - d) * sizeof (float));
            pushOnly (in, num);
            return;
        }
        for (int done = 0; done < num;)
        {
            const int at = (int) (w & mask), from = (int) ((w - delay) & mask);
            const int run = juce::jmin (num - done, size - at, juce::jmin (size - from, d, kPiece));
            float fresh[kPiece];
            std::memcpy (fresh, in + done, (size_t) run * sizeof (float));
            std::memcpy (out + done, buf.data() + from, (size_t) run * sizeof (float));
            std::memcpy (buf.data() + at, fresh, (size_t) run * sizeof (float));
            w += (uint32_t) run;
            done += run;
        }
    }

    /** In-place delay fused with per-sample gain multiplication and minimum-gain tracking (requires d >= num). */
    void processAndMultiply (float* io, const float* gain, int num, float& minGain) noexcept
    {
        using namespace st::dsp;
        const int size = (int) mask + 1, d = (int) delay;
        if (d < num || size - d < num)
        {
            process (io, io, num);
            Float4 vLeast = four (minGain);
            int i = 0;
            for (; i + 4 <= num; i += 4)
            {
                const Float4 vg = load4 (gain + i);
                store4 (io + i, load4 (io + i) * vg);
                vLeast = smaller (vLeast, vg);
            }
            float least = juce::jmin (juce::jmin (lane (vLeast, 0), lane (vLeast, 1)), juce::jmin (lane (vLeast, 2), lane (vLeast, 3)));
            for (; i < num; ++i) { io[i] *= gain[i]; least = gain[i] < least ? gain[i] : least; }
            minGain = least;
            return;
        }
        Float4 vLeast = four (minGain);
        float least = minGain;
        for (int done = 0; done < num;)
        {
            const int at = (int) (w & mask), from = (int) ((w - delay) & mask);
            const int run = juce::jmin (num - done, size - at, size - from);
            // d >= num >= run, so [at, at+run) and [from, from+run) never overlap: write input first, then read+mul directly into io.
            std::memcpy (buf.data() + at, io + done, (size_t) run * sizeof (float));
            const float* rd = buf.data() + from;
            const float* g = gain + done;
            float* dst = io + done;
            int i = 0;
            for (; i + 4 <= run; i += 4)
            {
                const Float4 vg = load4 (g + i);
                store4 (dst + i, load4 (rd + i) * vg);
                vLeast = smaller (vLeast, vg);
            }
            for (; i < run; ++i) { dst[i] = rd[i] * g[i]; least = g[i] < least ? g[i] : least; }
            w += (uint32_t) run;
            done += run;
        }
        minGain = juce::jmin (least, juce::jmin (juce::jmin (lane (vLeast, 0), lane (vLeast, 1)), juce::jmin (lane (vLeast, 2), lane (vLeast, 3))));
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
        using namespace st::dsp;
        constexpr int kPiece = 64;
        float line[kTaps - 1 + kPiece];
        for (int done = 0; done < num;)
        {
            const int n = juce::jmin (kPiece, num - done);
            const float* oldest = hist.data() + pos;                        // the last kTaps samples in a row
            std::memcpy (line, oldest + 1, (size_t) (kTaps - 1) * sizeof (float));
            std::memcpy (line + kTaps - 1, x + done, (size_t) n * sizeof (float));
            const float* now = line + kTaps - 1;                            // now[i] = x[i], now[i - k] = k samples earlier
            float* o = out + done;
            if (st::dsp::peakOf (line, kTaps - 1 + n) * mostGain > limit)
            {
                const float* c0 = coeffs[0].data();
                const float* c1 = coeffs[1].data();
                const float* c2 = coeffs[2].data();
                const float* c3 = coeffs[3].data();
                int i = 0;
                for (; i + 4 <= n; i += 4)
                {
                    Float4 p0 = four (0.0f), p1 = p0, p2 = p0, p3 = p0;
                    const float* base = now + i;
                    for (int j = 0; j < kTaps; ++j)
                    {
                        const Float4 xj = load4 (base - j);
                        p0 += xj * four (c0[j]);
                        p1 += xj * four (c1[j]);
                        p2 += xj * four (c2[j]);
                        p3 += xj * four (c3[j]);
                    }
                    Float4 m = magnitude (load4 (base - kDelay));
                    m = larger (larger (m, magnitude (p0)), larger (magnitude (p1), larger (magnitude (p2), magnitude (p3))));
                    store4 (o + i, m);
                }
                for (; i < n; ++i)
                {
                    float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f, p3 = 0.0f;
                    const float* base = now + i;
                    for (int j = 0; j < kTaps; ++j)
                    {
                        const float xj = base[-j];
                        p0 += xj * c0[j]; p1 += xj * c1[j]; p2 += xj * c2[j]; p3 += xj * c3[j];
                    }
                    float m = std::abs (base[-kDelay]);
                    m = juce::jmax (m, juce::jmax (juce::jmax (std::abs (p0), std::abs (p1)), juce::jmax (std::abs (p2), std::abs (p3))));
                    o[i] = m;
                }
            }
            else
            {
                int i = 0;
                const float* base = now - kDelay;
                for (; i + 4 <= n; i += 4) store4 (o + i, magnitude (load4 (base + i)));
                for (; i < n; ++i) o[i] = std::abs (base[i]);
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
