#pragma once
#include <st_shell/st_shell.h>

namespace stmaster
{

/** Parameter IDs. Permanent: never rename them after a release (sessions and presets depend on them). */
namespace ids
{
    inline const juce::String threshold      = "threshold";
    inline const juce::String inputGain      = "input_gain";
    inline const juce::String output         = "output";          // the ceiling ("Out")
    inline const juce::String balance        = "balance";
    inline const juce::String smooth         = "smooth";
    inline const juce::String release        = "release";
    inline const juce::String transientLink  = "transient_link";
    inline const juce::String sustainLink    = "sustain_link";
    inline const juce::String linkLock       = "link_lock";       // the chain between Transients and Sustain
    inline const juce::String unityGain      = "unity_gain";      // 1:1
    inline const juce::String delta          = "delta";
    inline const juce::String oversampling   = "oversampling";
    inline const juce::String truePeak       = "true_peak";
    inline const juce::String dcFilter       = "dc_filter";
    inline const juce::String dither         = "dither";          // Off, 16, 18, 20, 22, 24 bit
    inline const juce::String noiseShaping   = "noise_shaping";
    inline const juce::String external       = "external";        // EXT side chain
    inline const juce::String bypass         = "bypass";
    inline const juce::String lookahead      = "lookahead";       // of the limiter: 1.9, 3, 5, 10 ms
}

/** Limits shared by the DSP, the UI and the tests. */
namespace limits
{
    constexpr float thresholdMin = -30.0f, thresholdMax = 0.0f;
    constexpr float outputMin = -30.0f, outputMax = 0.0f;
    constexpr float smoothMin = 0.083f, smoothMax = 3.0f;      // ms
    constexpr float releaseMin = 0.10f, releaseMax = 0.40f;    // ms
    constexpr int numOversampling = 7;                          // Off, 2x .. 64x
    constexpr int numLookahead = 4;                             // 1.9, 3, 5, 10 ms
}

juce::StringArray getOversamplingNames();
juce::StringArray getLookaheadNames();
juce::StringArray getDitherNames();
juce::StringArray getNoiseShapingNames();
/** Bits for a dither choice index (0 = off). */
int ditherBits (int choice) noexcept;

/** Parameters Global Lock keeps when a preset loads (levels and the output stage; the sound controls change). */
juce::StringArray getGlobalLockParameters();
/** Parameters that belong to the session, never to a preset or an A/B slot: EXT, Delta and Bypass. */
juce::StringArray getSessionParameters();

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace stmaster
