#pragma once
#include "Params.h"
#include "dsp/Engine.h"

class StMasterProcessor : public st::ProcessorBase,
                          private juce::AudioProcessorValueTreeState::Listener,
                          private juce::AsyncUpdater,
                          private juce::Timer
{
public:
    StMasterProcessor();
    ~StMasterProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    bool isBusesLayoutSupported (const BusesLayout&) const override;

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    stmaster::dsp::Engine& getEngine() noexcept { return engine; }
    double getSampleRateOrDefault() const noexcept { return getSampleRate() > 0.0 ? getSampleRate() : 48000.0; }
    float getThresholdDb() const noexcept { return refs.threshold.get(); }
    bool isSidechainConnected() const noexcept { return sidechainConnected.load(); }

    /** Applies a pending change of oversampling or lookahead now (normally done on the message thread: oversampling at once, the
        lookahead when its value has rested for a quarter of a second). */
    void applyPendingChanges();
    /** The limiter's lookahead as it is set (see lookaheadOf). */
    float getLookaheadMs() const noexcept { return stmaster::lookaheadOf (refs.lookahead.get(), refs.lookaheadStep.getInt()); }

    //==============================================================================
    /** Global Lock (saved with the session, on by default): loading a preset changes only the sound controls and keeps
        the levels and the output stage (threshold, input, out, 1:1, delta, bypass, oversampling, lookahead, true peak, DC, dither). */
    bool isGlobalLock() const { return (bool) uiState.getProperty ("globalLock", true); }
    void setGlobalLock (bool);

    //==============================================================================
    /** Loudness Penalty preview: plays the output at a streaming service's normalised level (-1 = off). Not saved:
        it's a listening check, never part of a render. */
    void setPreviewService (int index);
    int getPreviewService() const noexcept { return previewService; }
    float getPreviewGainDb() const noexcept { return previewGain; }
    /** Called on the message thread when loudness readings changed (10 Hz at most). */
    std::function<void()> onLoudnessChanged;
    void resetLoudness();

    void prepareState (juce::ValueTree& state, const juce::ValueTree& saved, Origin) const override;
    void stateRestored() override;

private:
    stmaster::dsp::Engine engine;
    struct Refs
    {
        st::params::Ref threshold, inGain, output, balance, smooth, release, transientLink, sustainLink, unity, delta,
                        oversampling, truePeak, dc, dither, shaping, external, bypass, lookahead, lookaheadStep;
        void bind (juce::AudioProcessorValueTreeState&);
    } refs;
    st::params::ChangeWatcher watcher { apvts };
    std::atomic<bool> prepared { false };
    static constexpr juce::int32 lookaheadRest = 250;            // ms
    std::atomic<juce::uint32> lookaheadMoved { 0 };              // when its value last changed
    std::atomic<bool> lookaheadPending { false };
    std::atomic<bool> sidechainConnected { false };
    int previewService = -1;
    float previewGain = 0.0f;

    void updateEngineSettings() noexcept;
    void updateKeepParameters();
    void parameterChanged (const juce::String&, float) override;
    void handleAsyncUpdate() override { applyPendingChanges(); }
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StMasterProcessor)
};
