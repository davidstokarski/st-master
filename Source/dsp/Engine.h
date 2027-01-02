#pragma once
#include "HybridPlus.h"
#include "Output.h"
#include "Loudness.h"

namespace stmaster::dsp
{

struct EngineSettings
{
    HybridSettings hybrid;
    float inputDb = 0.0f;
    float outputDb = 0.0f;      // the ceiling ("Out")
    bool unityGain = false;     // 1:1: no make-up, peaks land at threshold + out
    bool delta = false;         // output what the dynamics remove, at its level in the input: no make-up, no Out
    bool truePeak = false;
    bool dcFilter = false;
    int ditherBits = 0;         // 0 = off
    Dither::Shaping shaping = Dither::Shaping::none;
    bool external = false;      // detect on the side-chain input
    bool bypass = false;

    ST_EQUAL_IF_ALL_MEMBERS_ARE (EngineSettings)
};

/** ST Master's whole signal path, independent of AudioProcessor (offline testable):

      input gain -> DC filter -> [oversample] -> Hybrid+ (detects on the main or side-chain input) -> [downsample]
      -> make-up (-threshold unless 1:1) and Out -> ceiling guard (sample or true peak) -> Delta -> dither
      -> bypass cross-fade (latency-aligned dry) -> preview gain (Loudness Penalty)

    Latency = oversampling filters + Hybrid+ (lookahead + 3 ms) + ceiling guard (1 ms + 6 samples); constant for a given
    oversampling factor and lookahead. prepare(), setOversampling() and setLookahead() on the message thread; process() in
    chunks of <= maxBlock. */
class Engine
{
public:
    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset() noexcept;

    /** 0 = off, 1..6 = 2x..64x. Re-prepares: message thread, processing suspended. */
    void setOversampling (int index);
    int getOversampling() const noexcept { return osIndex; }
    /** The limiter's window, up to maxLookaheadMs. Re-prepares: message thread, processing suspended. */
    void setLookahead (float ms);
    float getLookahead() const noexcept { return lookMs; }
    static constexpr float maxLookaheadMs = 10.0f;
    int getLatencySamples() const noexcept { return latency; }
    /** The latency an oversampling choice has at the prepared sample rate, with the lookahead set. */
    int latencyFor (int osIndexToCheck) const noexcept;

    void setSettings (const EngineSettings&) noexcept;
    const EngineSettings& getSettings() const noexcept { return settings; }

    /** Processes `main` in place (n <= maxBlockSize). `sidechain` may be null or have no channels. */
    void process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept;

    /** Loudness Penalty preview: extra playback gain on the output (dB; 0 = off). Any thread. */
    void setPreviewGainDb (float db) noexcept { previewDb.store (db); }

    /** Where the level after the input gain goes (the IN meter). Set before processing starts. */
    st::MeterSource* inputMeter = nullptr;

    // Meters (any thread)
    std::array<std::atomic<float>, 2> grPeakDb { { 0.0f, 0.0f } };   // deepest gain reduction since the UI took it (<= 0)
    /** Returns the deepest gain reduction per channel since the last call (UI). */
    std::array<float, 2> takeGainReduction() noexcept;
    st::LevelHistory history;          // in (latency-aligned) / out levels and gain reduction for the display
    LoudnessMeter loudness;            // output loudness (paused while bypassed)

private:
    EngineSettings settings;
    HybridPlus hybrid;
    CeilingGuard guard;
    Dither dither;
    st::dsp::Oversampler oversampler;
    st::dsp::DcBlocker dc;
    st::dsp::DelayLine dryDelay, deltaDelay;
    st::dsp::LinearSmoother inGain, makeup, bypassAmount, deltaAmount, preview;

    juce::AudioBuffer<float> dry, deltaBuf, work;
    std::atomic<float> previewDb { 0.0f };
    double fs = 48000.0;
    int maxBlock = 64, channels = 2, osIndex = 0, latency = 0;
    float lookMs = 1.9f;
    bool prepared = false;

    // history frame accumulation (~2.5 ms frames)
    int frameLength = 120, frameCount = 0;
    float frameIn = 0.0f, frameOut = 0.0f, frameGr = 0.0f;

    void prepareHybrid();
    void applySettings() noexcept;
    float ceiling = 1.0f;              // what the guard holds the output to
    float previewSeen = 0.0f;          // the preview gain's dB value the smoother has been told

    void updateLatency() noexcept;
    void pushGr (int c, float db) noexcept;
    void processChunk (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept;
};

} // namespace stmaster::dsp
