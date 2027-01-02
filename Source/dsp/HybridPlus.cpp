#include "HybridPlus.h"

namespace stmaster::dsp
{

void HybridPlus::prepare (double baseRate, int f, int numChannels, int lookahead)
{
    factor = juce::jmax (1, f);
    rate = baseRate * factor;
    channels = juce::jlimit (1, 2, numChannels);
    const auto& look = lookaheads[(size_t) juce::jlimit (0, (int) lookaheads.size() - 1, lookahead)];
    limW = factor * samplesFor (look.windowMs, baseRate);
    holdW = factor * samplesFor (look.holdMs, baseRate);
    smoothMaxW = factor * samplesFor (smoothMaxMs, baseRate);

    for (auto& c : ch)
    {
        c.limHold.prepare (holdW + 1);
        c.limAvg.prepare (limW + 1, 0.0f);
        c.limAvg.setWindow (limW + 1);
        c.finalHold.prepare (smoothMaxW + 1);
        c.finalAvg.prepare (smoothMaxW + 1, 1.0f);
        c.keyDelay.prepare (limW);
        c.keyDelay.setDelay (limW);
        c.mainDelay.prepare (limW + smoothMaxW);
        c.mainDelay.setDelay (limW + smoothMaxW);
        c.gainDelay.prepare (smoothMaxW);
    }
    susCoef = 1.0f - (float) std::exp (-1.0 / (0.040 * rate));
    setSettings ({});
    reset();
}

void HybridPlus::reset() noexcept
{
    for (auto& c : ch)
    {
        c.limHold.reset();
        c.limAvg.reset();
        c.finalHold.reset();
        c.finalAvg.reset();
        c.keyDelay.reset();
        c.mainDelay.reset();
        c.gainDelay.reset (1.0f);
        c.lp = c.env = c.sustain = 0.0f;
    }
}

void HybridPlus::setSettings (const HybridSettings& s) noexcept
{
    tDb = juce::jlimit (-60.0f, 0.0f, s.thresholdDb);
    tLin = juce::Decibels::decibelsToGain (tDb);
    const float b = juce::jlimit (0.0f, 1.0f, s.balance);
    blend = detectorBlend (b);
    lpCoef = 1.0f - (float) std::exp (-juce::MathConstants<double>::twoPi * detectorCutoff (b) / rate);
    limShare = 1.0f - clipShare (b);
    relCoef = 1.0f - (float) std::exp (-1.0 / (juce::jmax (0.01f, s.releaseMs) * 0.001 * rate));
    linkT = juce::jlimit (0.0f, 1.0f, s.transientLink);
    linkS = juce::jlimit (0.0f, 1.0f, s.sustainLink);

    smoothW = juce::jlimit (1, smoothMaxW, juce::roundToInt (s.smoothMs * 0.001 * rate));
    for (auto& c : ch)
    {
        c.finalAvg.setWindow (smoothW + 1);
        c.gainDelay.setDelay (smoothMaxW - smoothW);
    }
}

void HybridPlus::process (float* const* main, const float* const* key, int numChannels, int n, float* minGain) noexcept
{
    const int nc = juce::jlimit (1, channels, numChannels);
    for (int c = 0; c < nc; ++c) minGain[c] = 1.0f;
    for (int done = 0; done < n; done += kPiece)
    {
        float* m[2] = { main[0] + done, nc > 1 ? main[1] + done : nullptr };
        const float* k[2] = { key[0] + done, nc > 1 ? key[1] + done : nullptr };
        processPiece (m, k, nc, juce::jmin ((int) kPiece, n - done), minGain);
    }
}

/** Step by step over the piece, so that everything but the filters runs over several samples at once. */
void HybridPlus::processPiece (float* const* main, const float* const* key, int nc, int n, float* minGain) noexcept
{
    float dip[2][kPiece], gain[2][kPiece];

    // 1) limiter gain reduction (dB, <= 0), per channel
    for (int c = 0; c < nc; ++c)
    {
        auto& s = ch[(size_t) c];
        const float* k = key[c];
        float* req = dip[c];
        const float coef = lpCoef, mix = blend, t = tLin;
        float lp = s.lp;
        for (int i = 0; i < n; ++i)
        {
            lp += coef * (k[i] - lp);
            req[i] = lp;
        }
        s.lp = lp;
        for (int i = 0; i < n; ++i) req[i] = std::abs (k[i] + mix * (req[i] - k[i]));

        if (limShare > 0.0f && st::dsp::peakOf (req, n) > t)
        {
            const float db = tDb, share = limShare;
            for (int i = 0; i < n; ++i)
            {
                const float over = (db - fastGainToDb (req[i])) * share;
                req[i] = req[i] > t ? over : 0.0f;
            }
        }
        else std::fill (req, req + n, 0.0f);

        s.limHold.process (req, req, n, holdW + 1);
        s.limAvg.process (req, req, n);
    }

    // the release, split into a slow floor (sustain) and what dips below it (transients), and
    // 2) stereo link per part (towards the deeper reduction, so the ceiling stays safe)
    {
        const float rel = relCoef, slow = susCoef;
        if (nc == 2)
        {
            auto& s0 = ch[0];
            auto& s1 = ch[1];
            float env0 = s0.env, env1 = s1.env, sustain0 = s0.sustain, sustain1 = s1.sustain;
            float sus[2][kPiece], fast[2][kPiece];
            for (int i = 0; i < n; ++i)
            {
                const float avg0 = dip[0][i], avg1 = dip[1][i];
                env0 = avg0 < env0 ? avg0 : env0 + (avg0 - env0) * rel;
                env1 = avg1 < env1 ? avg1 : env1 + (avg1 - env1) * rel;
                sustain0 += (env0 - sustain0) * slow;
                sustain1 += (env1 - sustain1) * slow;
                const float a = env0 < sustain0 ? sustain0 : env0, b = env1 < sustain1 ? sustain1 : env1;
                sus[0][i] = a;  fast[0][i] = env0 - a;
                sus[1][i] = b;  fast[1][i] = env1 - b;
            }
            s0.env = env0; s1.env = env1; s0.sustain = sustain0; s1.sustain = sustain1;

            const float ls = linkS, lt = linkT;
            for (int i = 0; i < n; ++i)
            {
                const float a = sus[0][i], b = sus[1][i], p = fast[0][i], q = fast[1][i];
                const float sMin = b < a ? b : a, fMin = q < p ? q : p;
                dip[0][i] = a + ls * (sMin - a) + p + lt * (fMin - p);
                dip[1][i] = b + ls * (sMin - b) + q + lt * (fMin - q);
            }
        }
        else
        {
            auto& s = ch[0];
            float env = s.env, sustain = s.sustain;
            for (int i = 0; i < n; ++i)
            {
                const float avg = dip[0][i];
                env = avg < env ? avg : env + (avg - env) * rel;
                sustain += (env - sustain) * slow;
                const float a = env < sustain ? sustain : env;
                dip[0][i] = a + (env - a);
            }
            s.env = env; s.sustain = sustain;
        }
    }

    // 3) clip what is left, 4) smooth the total over the Smooth window, apply to the delayed signal
    for (int c = 0; c < nc; ++c)
    {
        auto& s = ch[(size_t) c];
        float* gl = dip[c];
        bool reduces = false;
        for (int i = 0; i < n; ++i) reduces |= gl[i] < -1.0e-6f;
        if (reduces)
            for (int i = 0; i < n; ++i)
            {
                const float g = fastDbToGain (gl[i]);
                gl[i] = gl[i] < -1.0e-6f ? g : 1.0f;
            }
        else std::fill (gl, gl + n, 1.0f);

        float* g = gain[c];
        s.keyDelay.process (key[c], g, n);
        const float t = tLin;
        for (int i = 0; i < n; ++i)
        {
            const float kd = std::abs (g[i]) * gl[i];
            const float clipped = gl[i] * (t / kd);
            g[i] = kd > t ? clipped : gl[i];
        }
        s.finalHold.process (g, g, n, smoothW + 1);
        s.finalAvg.process (g, g, n);
        s.gainDelay.process (g, g, n);
        s.mainDelay.process (main[c], main[c], n);
        float least = minGain[c];
        float* x = main[c];
        for (int i = 0; i < n; ++i)
        {
            x[i] = x[i] * g[i];
            least = g[i] < least ? g[i] : least;
        }
        minGain[c] = least;
    }
}

} // namespace stmaster::dsp
