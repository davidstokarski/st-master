#include "Engine.h"

namespace stmaster::dsp
{

namespace
{
    constexpr int kMaxOsIndex = 6;   // 64x
    constexpr int kMaxLookIndex = (int) HybridPlus::lookaheads.size() - 1;   // the longest
}

void Engine::prepare (double sampleRate, int maxBlockSize, int numChannels)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxBlock = juce::jmax (1, maxBlockSize);
    channels = juce::jlimit (1, 2, numChannels);

    oversampler.prepare (fs, maxBlock, 4, kMaxOsIndex);   // main + side chain
    oversampler.setFactorIndex (osIndex);
    hybrid.prepare (fs, 1 << osIndex, channels, lookIndex);
    guard.prepare (fs, channels);
    dither.prepare (fs);
    dc.prepare (fs, channels, 5.0);
    loudness.prepare (fs, channels);

    int maxLatency = 0;
    for (int i = 0; i <= kMaxOsIndex; ++i) maxLatency = juce::jmax (maxLatency, oversampler.getLatencySamples (i) + HybridPlus::latencyFor (fs, kMaxLookIndex));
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
    prepareHybrid();
}

void Engine::setLookahead (int index)
{
    lookIndex = juce::jlimit (0, kMaxLookIndex, index);
    if (prepared) prepareHybrid();
}

void Engine::prepareHybrid()
{
    hybrid.prepare (fs, 1 << osIndex, channels, lookIndex);
    hybrid.setSettings (settings.hybrid);
    updateLatency();
    reset();
}

int Engine::latencyFor (int i) const noexcept
{
    return oversampler.getLatencySamples (juce::jlimit (0, kMaxOsIndex, i)) + HybridPlus::latencyFor (fs, lookIndex) + guard.getLatency();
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
    if (s.delta && ! settings.delta) guard.resetAux();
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
    const int safeN = juce::jmin (n, main.getNumSamples());
    if (safeN <= maxBlock)
    {
        processChunk (main, sidechain, safeN);
        return;
    }
    const bool validSc = sidechain != nullptr && sidechain->getNumChannels() > 0 && sidechain->getNumSamples() >= safeN;
    for (int start = 0; start < safeN; start += maxBlock)
    {
        const int chunkN = juce::jmin (maxBlock, safeN - start);
        float* ptrs[2] = { main.getWritePointer (0, start), nc > 1 ? main.getWritePointer (1, start) : nullptr };
        juce::AudioBuffer<float> subMain (ptrs, nc, chunkN);
        if (validSc)
        {
            const int scCh = juce::jmin (2, sidechain->getNumChannels());
            float* sp[2] = { const_cast<float*> (sidechain->getReadPointer (0, start)),
                             scCh > 1 ? const_cast<float*> (sidechain->getReadPointer (1, start)) : nullptr };
            juce::AudioBuffer<float> subSc (sp, scCh, chunkN);
            processChunk (subMain, &subSc, chunkN);
        }
        else
        {
            processChunk (subMain, nullptr, chunkN);
        }
    }
}

void Engine::processChunk (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* sidechain, int n) noexcept
{
    const int nc = juce::jmin (channels, main.getNumChannels());
    const auto& s = settings;

    // 1) input gain, IN meter, DC filter
    const auto scaleOne = [n, nc] (st::dsp::LinearSmoother& gain, juce::AudioBuffer<float>& b)
    {
        if (gain.isSmoothing())
        {
            float* p0 = b.getWritePointer (0);
            float* p1 = nc > 1 ? b.getWritePointer (1) : nullptr;
            for (int i = 0; i < n; ++i)
            {
                const float g = gain.getNext();
                p0[i] *= g;
                if (p1 != nullptr) p1[i] *= g;
            }
        }
        else if (const float g = gain.getCurrent(); ! juce::exactlyEqual (g, 1.0f))
            for (int c = 0; c < nc; ++c) juce::FloatVectorOperations::multiply (b.getWritePointer (c), g, n);
    };
    const auto scaleTwo = [n, nc] (st::dsp::LinearSmoother& gain, juce::AudioBuffer<float>& b1, juce::AudioBuffer<float>& b2)
    {
        if (gain.isSmoothing())
        {
            float* a0 = b1.getWritePointer (0); float* a1 = nc > 1 ? b1.getWritePointer (1) : nullptr;
            float* d0 = b2.getWritePointer (0); float* d1 = nc > 1 ? b2.getWritePointer (1) : nullptr;
            for (int i = 0; i < n; ++i)
            {
                const float g = gain.getNext();
                a0[i] *= g; d0[i] *= g;
                if (a1 != nullptr) { a1[i] *= g; d1[i] *= g; }
            }
        }
        else if (const float g = gain.getCurrent(); ! juce::exactlyEqual (g, 1.0f))
            for (int c = 0; c < nc; ++c)
            {
                juce::FloatVectorOperations::multiply (b1.getWritePointer (c), g, n);
                juce::FloatVectorOperations::multiply (b2.getWritePointer (c), g, n);
            }
    };

    scaleOne (inGain, main);
    if (inputMeter != nullptr) inputMeter->push (main.getArrayOfReadPointers(), nc, n);
    if (s.dcFilter) dc.process (main, n);

    for (int c = 0; c < nc; ++c) std::memcpy (dry.getWritePointer (c), main.getReadPointer (c), (size_t) n * sizeof (float));

    // 2) main (+ side chain as the key) into Hybrid+, bypassing oversampler copies at 1x and downsampling only main channels
    const bool ext = s.external && sidechain != nullptr && sidechain->getNumChannels() > 0 && sidechain->getNumSamples() >= n;
    float hybridGain[2] = { 1.0f, 1.0f };
    if (osIndex == 0)
    {
        float* mainPtrs[2] = { main.getWritePointer (0), nc > 1 ? main.getWritePointer (1) : nullptr };
        const float* keyPtrs[2] = { mainPtrs[0], mainPtrs[1] };
        if (ext)
        {
            keyPtrs[0] = sidechain->getReadPointer (0);
            keyPtrs[1] = nc > 1 ? sidechain->getReadPointer (juce::jmin (1, sidechain->getNumChannels() - 1)) : nullptr;
        }
        hybrid.process (mainPtrs, keyPtrs, nc, n, hybridGain);
    }
    else if (! ext)
    {
        juce::dsp::AudioBlock<float> mainBlock (main.getArrayOfWritePointers(), (size_t) nc, (size_t) n);
        auto up = oversampler.processUp (juce::dsp::AudioBlock<const float> (mainBlock));
        const int upN = (int) up.getNumSamples();
        float* mainPtrs[2] = { up.getChannelPointer (0), nc > 1 ? up.getChannelPointer (1) : nullptr };
        const float* keyPtrs[2] = { mainPtrs[0], mainPtrs[1] };
        hybrid.process (mainPtrs, keyPtrs, nc, upN, hybridGain);
        oversampler.processDown (mainBlock);
    }
    else
    {
        for (int c = 0; c < nc; ++c) std::memcpy (work.getWritePointer (c), main.getReadPointer (c), (size_t) n * sizeof (float));
        for (int c = 0; c < nc; ++c)
            std::memcpy (work.getWritePointer (2 + c), sidechain->getReadPointer (juce::jmin (c, sidechain->getNumChannels() - 1)), (size_t) n * sizeof (float));
        int workChannels = 2 + nc;
        if (nc == 1) { work.clear (1, 0, n); workChannels = 3; }

        juce::dsp::AudioBlock<float> workBlock (work.getArrayOfWritePointers(), (size_t) workChannels, (size_t) n);
        auto up = oversampler.processUp (juce::dsp::AudioBlock<const float> (workBlock));
        const int upN = (int) up.getNumSamples();

        float* mainPtrs[2] = { up.getChannelPointer (0), nc > 1 ? up.getChannelPointer (1) : nullptr };
        const float* keyPtrs[2] = { up.getChannelPointer (2), nc > 1 ? up.getChannelPointer (3) : nullptr };
        hybrid.process (mainPtrs, keyPtrs, nc, upN, hybridGain);

        // Downsample ONLY the main channels directly into `main` (skipping the 2 sidechain channels halves downsampling CPU).
        juce::dsp::AudioBlock<float> mainBlock (main.getArrayOfWritePointers(), (size_t) nc, (size_t) n);
        oversampler.processDown (mainBlock);
    }

    // 3) Delta = what the dynamics took away (dry aligned to here minus processed) — skipped when Delta listen is inactive
    dryDelay.process (dry, n);
    const bool deltaActive = s.delta || deltaAmount.isSmoothing() || deltaAmount.getCurrent() > 0.0f;
    if (deltaActive)
    {
        for (int c = 0; c < nc; ++c)
        {
            auto* d = deltaBuf.getWritePointer (c);
            const auto* x = dry.getReadPointer (c);
            const auto* y = main.getReadPointer (c);
            for (int i = 0; i < n; ++i) d[i] = x[i] - y[i];
        }
        scaleTwo (makeup, main, deltaBuf);
    }
    else
    {
        scaleOne (makeup, main);
    }

    // 4) ceiling guard
    float guardGain[2] = { 1.0f, 1.0f };
    guard.process (main.getArrayOfWritePointers(), deltaActive ? deltaBuf.getArrayOfWritePointers() : nullptr,
                   nc, n, ceiling, s.truePeak, ! ext, guardGain);

    // 5) Delta, dither, bypass (dry aligned to the end), preview
    if (deltaActive)
    {
        if (deltaAmount.isSmoothing())
        {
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
        }
        else if (const float d = deltaAmount.getCurrent(); d >= 1.0f)
        {
            for (int c = 0; c < nc; ++c) std::memcpy (main.getWritePointer (c), deltaBuf.getReadPointer (c), (size_t) n * sizeof (float));
        }
        else if (d > 0.0f)
        {
            for (int c = 0; c < nc; ++c)
            {
                auto* y = main.getWritePointer (c);
                const auto* db = deltaBuf.getReadPointer (c);
                for (int i = 0; i < n; ++i) y[i] += d * (db[i] - y[i]);
            }
        }
    }
    if (s.ditherBits > 0)
        dither.process (main.getArrayOfWritePointers(), nc, n, s.ditherBits, s.shaping, s.delta ? 1.0f : ceiling);

    deltaDelay.process (dry, n);
    if (bypassAmount.isSmoothing() || bypassAmount.getCurrent() > 0.0f)
    {
        if (bypassAmount.isSmoothing())
        {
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
        }
        else if (const float b = bypassAmount.getCurrent(); b >= 1.0f)
        {
            for (int c = 0; c < nc; ++c) std::memcpy (main.getWritePointer (c), dry.getReadPointer (c), (size_t) n * sizeof (float));
        }
        else
        {
            for (int c = 0; c < nc; ++c)
            {
                auto* y = main.getWritePointer (c);
                const auto* x = dry.getReadPointer (c);
                for (int i = 0; i < n; ++i) y[i] += b * (x[i] - y[i]);
            }
        }
    }

    if (! s.bypass) loudness.push (main.getArrayOfReadPointers(), nc, n);

    if (const float db = previewDb.load (std::memory_order_relaxed); ! juce::exactlyEqual (db, previewSeen))
    {
        previewSeen = db;
        preview.setTarget (juce::Decibels::decibelsToGain (db));
    }
    if (preview.isSmoothing() || std::abs (preview.getCurrent() - 1.0f) > 1.0e-6f)
        scaleOne (preview, main);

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
