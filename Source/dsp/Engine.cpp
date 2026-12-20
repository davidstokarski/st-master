#include "Engine.h"

namespace stmaster::dsp
{

namespace
{
    constexpr int kMaxOsIndex = 6;   // 64x
    int baseHybridLatency (double fs)
    {
        return juce::jmax (1, juce::roundToInt (HybridPlus::limiterWindowMs * 0.001 * fs)) + juce::jmax (1, juce::roundToInt (0.003 * fs));
    }
}

void Engine::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxBlock = juce::jmax (1, maxBlockSize);
    channels = juce::jlimit (1, 2, numChannels);

    oversampler.prepare (fs, maxBlock, 4, kMaxOsIndex);   // main + side chain
    oversampler.setFactorIndex (osIndex);
    hybrid.prepare (fs, 1 << osIndex, channels);
    guard.prepare (fs, channels);
    dither.prepare (fs);
    dc.prepare (fs, channels, 5.0);
    loudness.prepare (fs, channels);

    int maxLatency = 0;
    for (int i = 0; i <= kMaxOsIndex; ++i) maxLatency = juce::jmax (maxLatency, oversampler.getLatencySamples (i) + baseHybridLatency (fs));
    dryDelay.prepare (channels, maxLatency);
    deltaDelay.prepare (channels, guard.getLatency());
    deltaDelay.setDelay (guard.getLatency());

    dry.setSize (channels, maxBlock, false, true, true);
    deltaBuf.setSize (channels, maxBlock, false, true, true);
    work.setSize (4, maxBlock, false, true, true);

    for (auto* s : { &inGain, &makeup, &bypassAmount, &deltaAmount, &preview })
        s->prepare (fs, 20.0);

    frameLength = juce::jmax (1, juce::roundToInt (fs * 0.0025));
    history.setFrameRate (fs / frameLength);

    prepared = true;
    updateLatency();
    applySettings();
    // start at the settings, not at zero (no fade-in when playback starts)
    for (auto* sm : { &inGain, &makeup, &bypassAmount, &deltaAmount }) sm->setCurrentAndTarget (sm->getTarget());
    previewSeen = previewDb.load();
    preview.setCurrentAndTarget (juce::Decibels::decibelsToGain (previewSeen));
    reset();
}

void Engine::reset() noexcept
{
    oversampler.reset();
    hybrid.reset();
    guard.reset();
    dither.reset();
    dc.reset();
    dryDelay.reset();
    deltaDelay.reset();
    frameCount = 0;
    frameIn = frameOut = 0.0f;
    frameGr = 0.0f;
}

void Engine::setOversampling (int index)
{
    osIndex = juce::jlimit (0, kMaxOsIndex, index);
    if (! prepared) return;
    oversampler.setFactorIndex (osIndex);
    hybrid.prepare (fs, 1 << osIndex, channels);
    hybrid.setSettings (settings.hybrid);
    updateLatency();
    reset();
}

int Engine::latencyFor (int i) const noexcept
{
    return oversampler.getLatencySamples (juce::jlimit (0, kMaxOsIndex, i)) + baseHybridLatency (fs) + guard.getLatency();
}

void Engine::updateLatency() noexcept
{
    latency = latencyFor (osIndex);
    dryDelay.setDelay (oversampler.getLatencySamples (osIndex) + hybrid.getBaseLatency());
}

void Engine::setSettings (const EngineSettings& s) noexcept
{
    if (s == settings) return;   // called for every chunk
    if (s.dcFilter && ! settings.dcFilter) dc.reset();
    settings = s;
    applySettings();
}

void Engine::applySettings() noexcept
{
    const auto& s = settings;
    hybrid.setSettings (s.hybrid);
    inGain.setTarget (juce::Decibels::decibelsToGain (s.inputDb));
    const float t = juce::Decibels::decibelsToGain (s.hybrid.thresholdDb);
    const float out = juce::Decibels::decibelsToGain (s.outputDb);
    makeup.setTarget ((s.unityGain ? 1.0f : 1.0f / t) * out);
    ceiling = (s.unityGain ? t : 1.0f) * out;
    bypassAmount.setTarget (s.bypass ? 1.0f : 0.0f);
    deltaAmount.setTarget (s.delta ? 1.0f : 0.0f);
}

std::array<float, 2> Engine::takeGainReduction() noexcept
{
    return { grPeakDb[0].exchange (0.0f), grPeakDb[1].exchange (0.0f) };
}

void Engine::pushGr (int c, float db) noexcept
{
    auto& a = grPeakDb[(size_t) c];
    float cur = a.load (std::memory_order_relaxed);
    while (db < cur && ! a.compare_exchange_weak (cur, db, std::memory_order_relaxed)) {}
}

void Engine::process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept
{
    if (! prepared || n <= 0) return;
    const int nc = juce::jmin (channels, main.getNumChannels());
    if (nc <= 0) return;
    const auto& s = settings;

    // 1) input gain, IN meter, DC filter
    const auto scale = [n, nc] (st::dsp::LinearSmoother& gain, std::initializer_list<juce::AudioBuffer<float>*> buffers)
    {
        if (gain.isSmoothing())
            for (int i = 0; i < n; ++i)
            {
                const float g = gain.getNext();
                for (auto* b : buffers) for (int c = 0; c < nc; ++c) b->getWritePointer (c)[i] *= g;
            }
        else if (const float g = gain.getCurrent(); ! juce::exactlyEqual (g, 1.0f))
            for (auto* b : buffers)
                for (int c = 0; c < nc; ++c)
                {
                    float* x = b->getWritePointer (c);
                    for (int i = 0; i < n; ++i) x[i] *= g;
                }
    };
    scale (inGain, { &main });
    if (inputMeter != nullptr) inputMeter->push (main.getArrayOfReadPointers(), nc, n);
    if (s.dcFilter) dc.process (main, n);

    for (int c = 0; c < nc; ++c) dry.copyFrom (c, 0, main, c, 0, n);

    // 2) main (+ side chain as the key) into the oversampler
    const bool ext = s.external && sidechain != nullptr && sidechain->getNumChannels() > 0;
    for (int c = 0; c < nc; ++c) work.copyFrom (c, 0, main, c, 0, n);
    int workChannels = nc;
    if (ext)
    {
        for (int c = 0; c < nc; ++c)
            work.copyFrom (2 + c, 0, *sidechain, juce::jmin (c, sidechain->getNumChannels() - 1), 0, n);
        workChannels = 2 + nc;
        if (nc == 1) work.clear (1, 0, n);   // keep channel 1 defined when the key sits in 2..3
        if (nc == 1) workChannels = 3;
    }

    juce::dsp::AudioBlock<float> workBlock (work.getArrayOfWritePointers(), (size_t) workChannels, (size_t) n);
    auto up = oversampler.processUp (juce::dsp::AudioBlock<const float> (workBlock));
    const int upN = (int) up.getNumSamples();

    float* mainPtrs[2] = { up.getChannelPointer (0), nc > 1 ? up.getChannelPointer (1) : nullptr };
    const float* keyPtrs[2] = { mainPtrs[0], mainPtrs[1] };
    if (ext)
    {
        keyPtrs[0] = up.getChannelPointer (2);
        keyPtrs[1] = nc > 1 ? up.getChannelPointer (3) : nullptr;
    }
    float hybridGain[2] = { 1.0f, 1.0f };
    hybrid.process (mainPtrs, keyPtrs, nc, upN, hybridGain);

    oversampler.processDown (workBlock);
    for (int c = 0; c < nc; ++c) main.copyFrom (c, 0, work, c, 0, n);

    // 3) Delta = what the dynamics took away (dry aligned to here minus processed)
    dryDelay.process (dry, n);
    for (int c = 0; c < nc; ++c)
    {
        auto* d = deltaBuf.getWritePointer (c);
        const auto* x = dry.getReadPointer (c);
        const auto* y = main.getReadPointer (c);
        for (int i = 0; i < n; ++i) d[i] = x[i] - y[i];
    }

    // 4) make-up and Out, then the ceiling guard
    scale (makeup, { &main, &deltaBuf });
    float guardGain[2] = { 1.0f, 1.0f };
    guard.process (main.getArrayOfWritePointers(), deltaBuf.getArrayOfWritePointers(), nc, n, ceiling, s.truePeak, ! ext, guardGain);

    // 5) Delta, dither, bypass (dry aligned to the end), preview
    if (deltaAmount.isSmoothing() || deltaAmount.getCurrent() > 0.0f)
    for (int i = 0; i < n; ++i)
    {
        const float d = deltaAmount.getNext();
        if (d > 0.0f)
            for (int c = 0; c < nc; ++c)
            {
                auto* y = main.getWritePointer (c);
                y[i] += d * (deltaBuf.getReadPointer (c)[i] - y[i]);
            }
    }
    dither.process (main.getArrayOfWritePointers(), nc, n, s.ditherBits, s.shaping, s.delta ? 1.0f : ceiling);

    deltaDelay.process (dry, n);
    if (bypassAmount.isSmoothing() || bypassAmount.getCurrent() > 0.0f)
    for (int i = 0; i < n; ++i)
    {
        const float b = bypassAmount.getNext();
        if (b > 0.0f)
            for (int c = 0; c < nc; ++c)
            {
                auto* y = main.getWritePointer (c);
                y[i] += b * (dry.getReadPointer (c)[i] - y[i]);
            }
    }

    if (! s.bypass) loudness.push (main.getArrayOfReadPointers(), nc, n);

    if (const float db = previewDb.load (std::memory_order_relaxed); ! juce::exactlyEqual (db, previewSeen))
    {
        previewSeen = db;
        preview.setTarget (juce::Decibels::decibelsToGain (db));
    }
    if (preview.isSmoothing() || std::abs (preview.getCurrent() - 1.0f) > 1.0e-6f)
        for (int i = 0; i < n; ++i)
        {
            const float g = preview.getNext();
            for (int c = 0; c < nc; ++c) main.getWritePointer (c)[i] *= g;
        }

    // 6) meters and the display history
    float grDb = 0.0f;
    for (int c = 0; c < nc; ++c)
    {
        const float db = s.bypass ? 0.0f : juce::Decibels::gainToDecibels (hybridGain[c] * guardGain[c], -60.0f);
        pushGr (c, db);
        grDb = juce::jmin (grDb, db);
    }
    if (nc == 1) pushGr (1, grDb);

    for (int done = 0; done < n;)
    {
        const int num = juce::jmin (n - done, frameLength - frameCount);
        for (int c = 0; c < nc; ++c)
        {
            frameIn = juce::jmax (frameIn, st::dsp::peakOf (dry.getReadPointer (c) + done, num));
            frameOut = juce::jmax (frameOut, st::dsp::peakOf (main.getReadPointer (c) + done, num));
        }
        frameGr = juce::jmin (frameGr, grDb);
        done += num;
        frameCount += num;
        if (frameCount >= frameLength)
        {
            const float in = juce::Decibels::gainToDecibels (frameIn, -120.0f);
            history.push ({ in, juce::Decibels::gainToDecibels (frameOut, -120.0f), frameGr, in });
            frameCount = 0;
            frameIn = frameOut = 0.0f;
            frameGr = 0.0f;
        }
    }
}

} // namespace stmaster::dsp
