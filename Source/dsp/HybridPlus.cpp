#include "HybridPlus.h"

namespace stmaster::dsp
{

void HybridPlus::prepare (double baseRate, int f, int numChannels)
{
    factor = juce::jmax (1, f);
    rate = baseRate * factor;
    channels = juce::jlimit (1, 2, numChannels);
    limW = factor * juce::jmax (1, juce::roundToInt (limiterWindowMs * 0.001 * baseRate));
    smoothMaxW = factor * juce::jmax (1, juce::roundToInt (3.0 * 0.001 * baseRate));

    for (auto& c : ch)
    {
        c.limHold.prepare (limW + 1);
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

    float limDb[2] = { 0.0f, 0.0f }, sus[2] = { 0.0f, 0.0f }, fast[2] = { 0.0f, 0.0f };

    for (int i = 0; i < n; ++i)
    {
        // 1) limiter gain reduction (dB, <= 0), per channel
        for (int c = 0; c < nc; ++c)
        {
            auto& s = ch[(size_t) c];
            const float k = key[c][i];
            s.lp += lpCoef * (k - s.lp);
            const float det = std::abs (k + blend * (s.lp - k));
            const float req = (det > tLin && limShare > 0.0f) ? (tDb - fastGainToDb (det)) * limShare : 0.0f;

            const float held = s.limHold.push (req, limW + 1);
            const float avg = s.limAvg.push (held);
            s.env = avg < s.env ? avg : s.env + (avg - s.env) * relCoef;

            // split into a slow floor (sustain) and what dips below it (transients)
            s.sustain += (s.env - s.sustain) * susCoef;
            sus[c] = juce::jmax (s.env, s.sustain);
            fast[c] = s.env - sus[c];
        }

        // 2) stereo link per part (towards the deeper reduction, so the ceiling stays safe)
        if (nc == 2)
        {
            const float sMin = juce::jmin (sus[0], sus[1]), fMin = juce::jmin (fast[0], fast[1]);
            for (int c = 0; c < 2; ++c)
                limDb[c] = sus[c] + linkS * (sMin - sus[c]) + fast[c] + linkT * (fMin - fast[c]);
        }
        else
        {
            limDb[0] = sus[0] + fast[0];
        }

        // 3) clip what is left, 4) smooth the total over the Smooth window, apply to the delayed signal
        for (int c = 0; c < nc; ++c)
        {
            auto& s = ch[(size_t) c];
            const float gl = limDb[c] < -1.0e-6f ? fastDbToGain (limDb[c]) : 1.0f;
            const float kd = std::abs (s.keyDelay.push (key[c][i])) * gl;
            const float total = kd > tLin ? gl * (tLin / kd) : gl;

            const float held = s.finalHold.push (total, smoothW + 1);
            const float g = s.gainDelay.push (s.finalAvg.push (held));
            const float x = s.mainDelay.push (main[c][i]);
            main[c][i] = x * g;
            minGain[c] = juce::jmin (minGain[c], g);
        }
    }
}

} // namespace stmaster::dsp
