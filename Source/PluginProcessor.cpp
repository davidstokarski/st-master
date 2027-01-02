#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "FactoryPresets.h"
#include "ui/Style.h"

using namespace stmaster;

namespace
{
    constexpr int kChunk = 256;   // chunk cap (bounds 64x oversampling buffer memory while avoiding unnecessary slicing)
}

void StMasterProcessor::Refs::bind (juce::AudioProcessorValueTreeState& s)
{
    threshold.bind (s, ids::threshold);         inGain.bind (s, ids::inputGain);
    output.bind (s, ids::output);               balance.bind (s, ids::balance);
    smooth.bind (s, ids::smooth);               release.bind (s, ids::release);
    transientLink.bind (s, ids::transientLink); sustainLink.bind (s, ids::sustainLink);
    unity.bind (s, ids::unityGain);             delta.bind (s, ids::delta);
    oversampling.bind (s, ids::oversampling);   truePeak.bind (s, ids::truePeak);
    dc.bind (s, ids::dcFilter);                 dither.bind (s, ids::dither);
    shaping.bind (s, ids::noiseShaping);        external.bind (s, ids::external);
    bypass.bind (s, ids::bypass);               lookahead.bind (s, ids::lookahead);
    lookaheadStep.bind (s, ids::lookaheadStep);
}

StMasterProcessor::StMasterProcessor()
    : ProcessorBase (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                      .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                      .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false),
                     createParameterLayout())
{
    refs.bind (apvts);
    registerFactoryPresets (presets);
    stmaster::style::applyTheme();               // graphite, warm white and purple
    st::Knob::setDoubleClickEntersValue (true);  // double-click types a value, Cmd-click resets
    ab.keepParameters = getSessionParameters();
    updateKeepParameters();
    for (auto& id : { ids::oversampling, ids::lookahead, ids::lookaheadStep }) apvts.addParameterListener (id, this);
    engine.inputMeter = &inputMeter;
    startTimerHz (10);
}

StMasterProcessor::~StMasterProcessor()
{
    unregisterInstance();
    stopTimer();
    for (auto& id : { ids::oversampling, ids::lookahead, ids::lookaheadStep }) apvts.removeParameterListener (id, this);
    cancelPendingUpdate();
}

bool StMasterProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    if (in != out) return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void StMasterProcessor::setGlobalLock (bool b)
{
    uiState.setProperty ("globalLock", b, nullptr);
    updateKeepParameters();
}

void StMasterProcessor::updateKeepParameters()
{
    auto keep = getSessionParameters();
    if (isGlobalLock()) keep.addArray (getGlobalLockParameters());
    presets.keepParameters = keep;
}

void StMasterProcessor::stateRestored()
{
    updateKeepParameters();
    applyPendingChanges();
}

/** 0.2.8 had its lookahead as one of four entries: what it saved comes in with that time. */
void StMasterProcessor::prepareState (juce::ValueTree& state, const juce::ValueTree& saved, Origin) const
{
    static const juce::Identifier idName ("id"), valueName ("value");
    if (saved.getChildWithProperty (idName, ids::lookahead).isValid()) return;
    auto step = state.getChildWithProperty (idName, ids::lookaheadStep);
    if (! step.isValid()) return;                        // older still: the default
    const float ms = lookaheadOf (limits::lookaheadDefault, juce::roundToInt ((float) step.getProperty (valueName, 0.0f)));
    step.setProperty (valueName, 0.0f, nullptr);
    auto time = state.getChildWithProperty (idName, ids::lookahead);
    if (! time.isValid()) state.appendChild (time = juce::ValueTree (step.getType(), { { idName, ids::lookahead } }), nullptr);
    time.setProperty (valueName, ms, nullptr);
}

void StMasterProcessor::parameterChanged (const juce::String& id, float)
{
    if (id != ids::lookahead) { triggerAsyncUpdate(); return; }
    // a time that is being dragged: each new one is a new latency and a short gap, so it waits for the value to rest (timerCallback)
    lookaheadMoved.store (juce::Time::getMillisecondCounter());
    lookaheadPending.store (true);
}

void StMasterProcessor::applyPendingChanges()
{
    if (! prepared.load (std::memory_order_acquire)) return;
    const int os = juce::jlimit (0, limits::numOversampling - 1, refs.oversampling.getInt());
    const float look = getLookaheadMs();
    const bool otherLook = ! juce::exactlyEqual (look, engine.getLookahead());
    if (os != engine.getOversampling() || otherLook)
    {
        // the oversampled stages and the limiter's window allocate: never on the audio thread
        suspendProcessing (true);
        if (os != engine.getOversampling()) engine.setOversampling (os);
        if (otherLook) engine.setLookahead (look);
        suspendProcessing (false);
    }
    setLatencySamples (engine.getLatencySamples());
}

void StMasterProcessor::updateEngineSettings() noexcept
{
    dsp::EngineSettings s;
    s.hybrid.thresholdDb = refs.threshold.get();
    s.hybrid.balance = refs.balance.get() * 0.01f;
    s.hybrid.smoothMs = refs.smooth.get();
    s.hybrid.releaseMs = refs.release.get();
    s.hybrid.transientLink = refs.transientLink.get() * 0.01f;
    s.hybrid.sustainLink = refs.sustainLink.get() * 0.01f;
    s.inputDb = refs.inGain.get();
    s.outputDb = refs.output.get();
    s.unityGain = refs.unity.getBool();
    s.delta = refs.delta.getBool();
    s.truePeak = refs.truePeak.getBool();
    s.dcFilter = refs.dc.getBool();
    s.ditherBits = ditherBits (refs.dither.getInt());
    s.shaping = (dsp::Dither::Shaping) juce::jlimit (0, 3, refs.shaping.getInt());
    s.external = refs.external.getBool();
    s.bypass = refs.bypass.getBool();
    engine.setSettings (s);
}

void StMasterProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    prepareShell (sampleRate);
    updateEngineSettings();
    watcher.mark();
    engine.setOversampling (juce::jlimit (0, limits::numOversampling - 1, refs.oversampling.getInt()));
    engine.setLookahead (getLookaheadMs());
    engine.prepare (sampleRate, kChunk, juce::jlimit (1, 2, getMainBusNumOutputChannels()));
    prepared.store (true, std::memory_order_release);
    setLatencySamples (engine.getLatencySamples());
    juce::ignoreUnused (samplesPerBlock);
}

void StMasterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    st::dsp::FastNoDenormals noDenormals;
    if (! prepared.load (std::memory_order_acquire)) return;
    const int total = buffer.getNumSamples();
    if (total <= 0) return;

    auto main = getBusBuffer (buffer, false, 0);
    for (int c = getMainBusNumInputChannels(); c < main.getNumChannels(); ++c) main.clear (c, 0, total);
    const int channels = juce::jmin (2, main.getNumChannels());
    if (channels == 0) return;

    auto sanitize = [] (float* p, int n) noexcept
    {
        st::dsp::Float4 acc = st::dsp::four (0.0f);
        int i = 0;
        for (; i + 4 <= n; i += 4) acc += st::dsp::load4 (p + i);
        float sum = st::dsp::lane (acc, 0) + st::dsp::lane (acc, 1) + st::dsp::lane (acc, 2) + st::dsp::lane (acc, 3);
        for (; i < n; ++i) sum += p[i];
        if (! std::isfinite (sum))
            for (int k = 0; k < n; ++k)
                if (! std::isfinite (p[k])) p[k] = 0.0f;
    };
    for (int c = 0; c < channels; ++c) sanitize (main.getWritePointer (c), total);

    auto sc = (getBusCount (true) > 1 && getChannelCountOfBus (true, 1) > 0)
                  ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();
    const bool hasSc = sc.getNumChannels() > 0 && sc.getNumSamples() >= total;
    sidechainConnected.store (hasSc, std::memory_order_relaxed);
    if (hasSc)
    {
        const int scCh = juce::jmin (2, sc.getNumChannels());
        for (int c = 0; c < scCh; ++c) sanitize (sc.getWritePointer (c), total);
    }

    if (watcher.take()) updateEngineSettings();

    if (total <= kChunk)
    {
        engine.process (main, hasSc ? &sc : nullptr, total);
    }
    else
    {
        for (int start = 0; start < total; start += kChunk)
        {
            const int n = juce::jmin (kChunk, total - start);
            float* ptrs[2] = { main.getWritePointer (0, start), channels > 1 ? main.getWritePointer (1, start) : nullptr };
            juce::AudioBuffer<float> chunk (ptrs, channels, n);

            juce::AudioBuffer<float> scChunk;
            if (hasSc)
            {
                float* sp[2] = { sc.getWritePointer (0, start), sc.getNumChannels() > 1 ? sc.getWritePointer (1, start) : nullptr };
                scChunk.setDataToReferTo (sp, juce::jmin (2, sc.getNumChannels()), n);
            }
            engine.process (chunk, hasSc ? &scChunk : nullptr, n);
        }
    }

    outputMeter.push (main.getArrayOfReadPointers(), channels, total);
    postAnalyzer.push (main.getArrayOfReadPointers(), channels, total);
}

//==============================================================================
void StMasterProcessor::timerCallback()
{
    if (lookaheadPending.load() && (juce::int32) (juce::Time::getMillisecondCounter() - lookaheadMoved.load()) >= lookaheadRest)   // (signed: it may have moved just now)
    {
        lookaheadPending.store (false);
        applyPendingChanges();
    }
    if (engine.loudness.poll())
    {
        if (previewService >= 0) setPreviewService (previewService);   // follow the measurement
        if (onLoudnessChanged) onLoudnessChanged();
    }
}

void StMasterProcessor::resetLoudness()
{
    engine.loudness.reset();
    if (onLoudnessChanged) onLoudnessChanged();
}

void StMasterProcessor::setPreviewService (int index)
{
    const auto& services = dsp::getStreamingServices();
    previewService = juce::isPositiveAndBelow (index, (int) services.size()) ? index : -1;
    previewGain = 0.0f;
    if (previewService >= 0 && engine.loudness.getSeconds() >= 10.0 && engine.loudness.getIntegrated() > dsp::LoudnessMeter::silence)
        previewGain = dsp::penaltyFor (services[(size_t) previewService], engine.loudness.getIntegrated(), engine.loudness.getTruePeakDb());
    engine.setPreviewGainDb (previewGain);
}

juce::AudioProcessorEditor* StMasterProcessor::createEditor()
{
    return new StMasterEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new StMasterProcessor();
}
