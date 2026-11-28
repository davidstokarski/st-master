#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "FactoryPresets.h"
#include "ui/Style.h"

using namespace stmaster;

namespace
{
    constexpr int kChunk = 64;   // parameter update granularity (samples)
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
    bypass.bind (s, ids::bypass);
}

StMasterProcessor::StMasterProcessor()
    : ProcessorBase (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                      .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                      .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false),
                     createParameterLayout())
{
    refs.bind (apvts);
    registerFactoryPresets (presets);
    stmaster::style::applyTheme();               // graphite with a violet cast
    st::Knob::setDoubleClickEntersValue (true);  // Pro-style: double-click types a value, Cmd-click resets
    ab.keepParameters = getSessionParameters();
    updateKeepParameters();
    apvts.addParameterListener (ids::oversampling, this);
    engine.inputMeter = &inputMeter;
    startTimerHz (10);
}

StMasterProcessor::~StMasterProcessor()
{
    unregisterInstance();
    stopTimer();
    apvts.removeParameterListener (ids::oversampling, this);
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

void StMasterProcessor::applyPendingChanges()
{
    if (! prepared) return;
    const int os = juce::jlimit (0, limits::numOversampling - 1, refs.oversampling.getInt());
    if (os != engine.getOversampling())
    {
        // the oversampled stages allocate: never on the audio thread
        suspendProcessing (true);
        engine.setOversampling (os);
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
    engine.setOversampling (juce::jlimit (0, limits::numOversampling - 1, refs.oversampling.getInt()));
    engine.prepare (sampleRate, kChunk, juce::jlimit (1, 2, getMainBusNumOutputChannels()));
    prepared = true;
    setLatencySamples (engine.getLatencySamples());
    juce::ignoreUnused (samplesPerBlock);
}

void StMasterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int total = buffer.getNumSamples();

    auto main = getBusBuffer (buffer, false, 0);
    for (int c = getMainBusNumInputChannels(); c < main.getNumChannels(); ++c) main.clear (c, 0, total);
    const int channels = juce::jmin (2, main.getNumChannels());
    if (channels == 0) return;

    const bool hasSc = getBusCount (true) > 1 && getChannelCountOfBus (true, 1) > 0;
    sidechainConnected.store (hasSc, std::memory_order_relaxed);
    auto sc = hasSc ? getBusBuffer (buffer, true, 1) : juce::AudioBuffer<float>();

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

        updateEngineSettings();
        engine.process (chunk, hasSc ? &scChunk : nullptr, n);
    }

    outputMeter.push (main.getArrayOfReadPointers(), channels, total);
    postAnalyzer.push (main.getArrayOfReadPointers(), channels, total);
}

//==============================================================================
void StMasterProcessor::timerCallback()
{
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
