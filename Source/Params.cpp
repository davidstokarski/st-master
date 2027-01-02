#include "Params.h"

namespace stmaster
{

using namespace st::params;

juce::StringArray getOversamplingNames() { return { "Off", "2x", "4x", "8x", "16x", "32x", "64x" }; }
juce::StringArray getDitherNames()       { return { "Off", "16", "18", "20", "22", "24" }; }
juce::StringArray getNoiseShapingNames() { return { "None", "Basic", "Optimized", "Weighted" }; }

int ditherBits (int choice) noexcept
{
    static constexpr int bits[] = { 0, 16, 18, 20, 22, 24 };
    return bits[juce::jlimit (0, 5, choice)];
}

float lookaheadOf (float ms, int step) noexcept
{
    if (step > 0) return limits::lookaheadSteps[(size_t) juce::jmin (step, (int) limits::lookaheadSteps.size() - 1)];
    return (float) juce::roundToInt (10.0f * juce::jlimit (limits::lookaheadMin, limits::lookaheadMax, ms)) / 10.0f;
}

juce::StringArray getGlobalLockParameters()
{
    return { ids::threshold, ids::inputGain, ids::output, ids::unityGain, ids::oversampling, ids::lookahead, ids::lookaheadStep,
             ids::truePeak, ids::dcFilter, ids::dither, ids::noiseShaping };
}

juce::StringArray getSessionParameters() { return { ids::external, ids::delta, ids::bypass }; }

namespace
{
    /** dB with two decimals. Typing a positive number into a "pull down" control (threshold, ceiling) means its negative:
        "4" = -4.00 dB. */
    juce::AudioParameterFloatAttributes pullDownDb()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return formatDb (v, 2, false, false); })
            .withValueFromStringFunction ([] (const juce::String& s)
            {
                const auto t = s.trim();
                const float v = parseDb (t);
                return t.startsWithChar ('+') ? v : -std::abs (v);
            })
            .withLabel ("dB");
    }

    juce::AudioParameterFloatAttributes fineMs (int decimals)
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([decimals] (float v, int) { return juce::String (v, decimals); })
            .withValueFromStringFunction ([] (const juce::String& s) { return plainNumbers (s).retainCharacters (".0123456789").getFloatValue(); })
            .withLabel ("ms");
    }

    juce::AudioParameterFloatAttributes percent1()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)) + "%"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return plainNumbers (s).retainCharacters ("-.0123456789").getFloatValue(); })
            .withLabel ("%");
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    {
        auto g = std::make_unique<juce::AudioProcessorParameterGroup> ("dynamics", "Dynamics", " | ");
        g->addChild (makeFloat (ids::threshold, "Threshold", linear (limits::thresholdMin, limits::thresholdMax, 0.01f), 0.0f, pullDownDb()));
        g->addChild (makeFloat (ids::balance, "Balance", linear (0.0f, 100.0f, 0.1f), 50.0f, percent1()));
        g->addChild (makeFloat (ids::smooth, "Smooth", logarithmic (limits::smoothMin, limits::smoothMax), limits::smoothMin, fineMs (3)));
        g->addChild (makeFloat (ids::release, "Release", logarithmic (limits::releaseMin, limits::releaseMax), 0.16f, fineMs (2)));
        g->addChild (makeFloat (ids::transientLink, "Transients Link", linear (0.0f, 100.0f, 0.1f), 0.0f, percent1()));
        g->addChild (makeFloat (ids::sustainLink, "Sustain Link", linear (0.0f, 100.0f, 0.1f), 0.0f, percent1()));
        g->addChild (makeBool (ids::linkLock, "Link Chain", true));
        layout.add (std::move (g));
    }
    {
        auto g = std::make_unique<juce::AudioProcessorParameterGroup> ("output", "Output", " | ");
        g->addChild (makeFloat (ids::inputGain, "Input Gain", linear (-24.0f, 24.0f, 0.01f), 0.0f, dbAttributes()));
        g->addChild (makeFloat (ids::output, "Out", linear (limits::outputMin, limits::outputMax, 0.01f), 0.0f, pullDownDb()));
        g->addChild (makeBool (ids::unityGain, "1:1 (Unity Gain)", false));
        g->addChild (makeBool (ids::delta, "Delta", false));
        g->addChild (makeChoice (ids::oversampling, "Oversampling", getOversamplingNames(), 0));
        g->addChild (makeBool (ids::truePeak, "True Peak", false));
        g->addChild (makeBool (ids::dcFilter, "DC Filter", false));
        g->addChild (makeChoice (ids::dither, "Dither", getDitherNames(), 0));
        g->addChild (makeChoice (ids::noiseShaping, "Noise Shaping", getNoiseShapingNames(), 0));
        g->addChild (makeBool (ids::external, "External Side Chain", false));
        g->addChild (makeBool (ids::bypass, "Bypass", false));
        layout.add (std::move (g));
    }
    // what came after the first release: at the end and with a higher version hint, so the others keep their places in every host
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { ids::lookaheadStep, 2 }, "Lookahead (as in 0.2.8)", juce::StringArray { "1.9 ms", "3 ms", "5 ms", "10 ms" }, 0));
    layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { ids::lookahead, 3 }, "Lookahead", linear (limits::lookaheadMin, limits::lookaheadMax, 0.1f), limits::lookaheadDefault,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1) + " ms"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return plainNumbers (s).retainCharacters (".0123456789").getFloatValue(); })));
    return layout;
}

} // namespace stmaster
