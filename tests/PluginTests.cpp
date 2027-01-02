// ST Master whole-plugin tests: the ceiling at every setting, true peak, latency, Delta / bypass nulls, 1:1, stereo
// links, oversampling, dither, loudness (BS.1770 / EBU Tech 3342), processor stress, state, presets, sessions of released
// versions (StateCompat.cpp; alone with --state-compat), and editor snapshots (--snapshot <dir>).
// --render <in.wav> <out.wav> [id=value ...] renders a file (latency compensated), for comparing measurements with other
// processors. --usecases <dir> [scene ...] renders the website videos.
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_pictures.h>
#include <st_shell/testing/st_load.h>
#include <st_shell/testing/st_window.h>
#include "PlainWaveRaster.h"
#include <algorithm>

using namespace stmaster;

namespace
{
int failures = 0;
void check (bool ok, const juce::String& what)
{
    if (! ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

void setParam (StMasterProcessor& p, const juce::String& id, float plain)
{
    auto& prm = p.param (id);
    prm.setValueNotifyingHost (prm.convertTo0to1 (plain));
}

std::unique_ptr<StMasterProcessor> makeProcessor (double sr = 48000.0, int block = 512, int channels = 2)
{
    auto p = std::make_unique<StMasterProcessor>();
    p->setPlayConfigDetails (channels, channels, sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

/** Runs a whole buffer through the processor in blocks; returns the output (same length, not latency compensated). */
juce::AudioBuffer<float> run (StMasterProcessor& p, const juce::AudioBuffer<float>& in, int block = 512)
{
    juce::AudioBuffer<float> out (in.getNumChannels(), in.getNumSamples());
    juce::AudioBuffer<float> buf (in.getNumChannels(), block);
    juce::MidiBuffer midi;
    for (int pos = 0; pos < in.getNumSamples(); pos += block)
    {
        const int n = juce::jmin (block, in.getNumSamples() - pos);
        buf.setSize (in.getNumChannels(), n, false, false, true);
        for (int c = 0; c < in.getNumChannels(); ++c) buf.copyFrom (c, 0, in, c, pos, n);
        p.processBlock (buf, midi);
        for (int c = 0; c < in.getNumChannels(); ++c) out.copyFrom (c, pos, buf, c, 0, n);
    }
    return out;
}

/** Music-like test signal: kick, snare, a panned hat, bass and a pad (seeded, deterministic). */
juce::AudioBuffer<float> music (double sr, double seconds, float gain = 1.0f)
{
    const int n = (int) (sr * seconds);
    juce::AudioBuffer<float> x (2, n);
    x.clear();
    juce::Random rng (7);
    const double beat = 0.5;
    for (int k = 0; k * beat < seconds; ++k)
    {
        const int s = (int) (k * beat * sr);
        const int m = juce::jmin (n - s, (int) (0.4 * sr));
        for (int i = 0; i < m; ++i)
        {
            const double t = i / sr;
            float v;
            if (k % 2 == 0)
            {
                static thread_local double ph = 0.0;
                if (i == 0) ph = 0.0;
                ph += juce::MathConstants<double>::twoPi * (50.0 + 120.0 * std::exp (-t * 30.0)) / sr;
                v = (float) (0.9 * std::sin (ph) * std::exp (-t * 8.0));
            }
            else
                v = (float) ((rng.nextFloat() * 2.0f - 1.0f) * 0.6 * std::exp (-t * 25.0) + 0.5 * std::sin (juce::MathConstants<double>::twoPi * 190.0 * t) * std::exp (-t * 20.0));
            x.addSample (0, s + i, v);
            x.addSample (1, s + i, v);
        }
        const int h = (int) ((k + 0.5) * beat * sr);
        for (int i = 0; i < (int) (0.05 * sr) && h + i < n; ++i)
            x.addSample (1, h + i, (float) (0.35 * (rng.nextFloat() * 2.0f - 1.0f) * std::exp (-(i / sr) * 80.0)));
    }
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const double bass = 0.35 * std::sin (juce::MathConstants<double>::twoPi * 55.0 * t) * (0.7 + 0.3 * std::sin (juce::MathConstants<double>::twoPi * 0.5 * t));
        const double pad = 0.12 * (std::sin (juce::MathConstants<double>::twoPi * 220.0 * t) + std::sin (juce::MathConstants<double>::twoPi * 277.0 * t)
                                   + std::sin (juce::MathConstants<double>::twoPi * 330.0 * t));
        x.addSample (0, i, (float) (bass + pad));
        x.addSample (1, i, (float) (bass + 0.8 * pad));
    }
    x.applyGain (gain * 0.8f / x.getMagnitude (0, n));
    return x;
}

float peakDb (const juce::AudioBuffer<float>& b, int from = 0, int to = -1)
{
    if (to < 0) to = b.getNumSamples();
    float m = 0.0f;
    for (int c = 0; c < b.getNumChannels(); ++c) m = juce::jmax (m, b.getMagnitude (c, from, to - from));
    return juce::Decibels::gainToDecibels (m, -200.0f);
}

/** True peak (4x interpolation) of a buffer. */
float truePeakDb (const juce::AudioBuffer<float>& b, int from = 0)
{
    float m = 0.0f;
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        dsp::TruePeakDetector d;
        for (int i = from; i < b.getNumSamples(); ++i) m = juce::jmax (m, d.push (b.getSample (c, i)));
    }
    return juce::Decibels::gainToDecibels (m, -200.0f);
}

bool allFinite (const juce::AudioBuffer<float>& b)
{
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
            if (! std::isfinite (b.getSample (c, i))) return false;
    return true;
}
} // namespace

//==============================================================================
static void testCeiling()
{
    std::cout << "Ceiling: sample peaks never exceed Out (every balance / smooth / release / oversampling)\n";
    const auto in = music (48000.0, 4.0, 1.6f);   // ~ +4 dBFS peaks
    for (int os : { 0, 1, 3 })
        for (float bal : { 0.0f, 25.0f, 40.0f, 50.0f, 75.0f, 100.0f })
            for (float smooth : { 0.083f, 1.0f, 3.0f })
            {
                auto p = makeProcessor();
                setParam (*p, ids::oversampling, (float) os);
                p->applyPendingChanges();
                setParam (*p, ids::threshold, -8.0f);
                setParam (*p, ids::output, -1.0f);
                setParam (*p, ids::balance, bal);
                setParam (*p, ids::smooth, smooth);
                setParam (*p, ids::release, bal < 50.0f ? 0.4f : 0.1f);
                const auto out = run (*p, in);
                const float pk = peakDb (out, 48000);
                check (allFinite (out), "finite output");
                check (pk <= -1.0f + 0.001f, "os " + juce::String (os) + " balance " + juce::String (bal) + " smooth " + juce::String (smooth)
                                             + ": peak " + juce::String (pk, 3) + " dB over the -1 dB ceiling");
                check (pk > -1.6f, "loud enough (peak " + juce::String (pk, 2) + ")");
            }
}

static void testTruePeak()
{
    std::cout << "True Peak: inter-sample peaks held at the ceiling\n";
    const auto in = music (48000.0, 4.0, 1.6f);
    for (float bal : { 0.0f, 50.0f, 100.0f })
        for (int os : { 0, 2 })
        {
            auto p = makeProcessor();
            setParam (*p, ids::oversampling, (float) os);
            p->applyPendingChanges();
            setParam (*p, ids::threshold, -8.0f);
            setParam (*p, ids::output, -1.0f);
            setParam (*p, ids::balance, bal);
            setParam (*p, ids::truePeak, 1.0f);
            const auto out = run (*p, in);
            const float tp = truePeakDb (out, 48000);
            check (tp <= -1.0f + 0.05f, "balance " + juce::String (bal) + " os " + juce::String (os) + ": true peak " + juce::String (tp, 3) + " dBTP");
        }
    // without True Peak a hard clip at 0 dBFS makes inter-sample overs; with it, none
    {
        auto p = makeProcessor();
        setParam (*p, ids::threshold, -8.0f);
        setParam (*p, ids::balance, 100.0f);
        const auto out = run (*p, in);
        std::cout << "  (no TP: sample peak " << peakDb (out, 48000) << ", true peak " << truePeakDb (out, 48000) << ")\n";
    }
}

static void testSampleRates()
{
    std::cout << "Sample rates: ceiling, true peak and latency at 44.1 and 96 kHz\n";
    for (double sr : { 44100.0, 96000.0 })
        for (int os : { 0, 2 })
        {
            auto p = makeProcessor (sr, 512);
            setParam (*p, ids::oversampling, (float) os);
            p->applyPendingChanges();
            setParam (*p, ids::threshold, -7.0f);
            setParam (*p, ids::output, -1.0f);
            setParam (*p, ids::truePeak, 1.0f);
            const auto in = music (sr, 3.0, 1.6f);
            const auto out = run (*p, in);
            const int from = (int) sr;
            check (peakDb (out, from) <= -1.0f + 0.001f, juce::String (sr) + " Hz os " + juce::String (os) + ": sample peak " + juce::String (peakDb (out, from), 3));
            check (truePeakDb (out, from) <= -1.0f + 0.06f, juce::String (sr) + " Hz os " + juce::String (os) + ": true peak " + juce::String (truePeakDb (out, from), 3));
            // impulse alignment
            juce::AudioBuffer<float> imp (2, (int) sr);
            imp.clear();
            imp.setSample (0, 500, 0.2f);
            auto q = makeProcessor (sr, 256);
            setParam (*q, ids::oversampling, (float) os);
            q->applyPendingChanges();
            const auto r = run (*q, imp, 256);
            int at = 0; float best = 0.0f;
            for (int i = 0; i < r.getNumSamples(); ++i) if (std::abs (r.getSample (0, i)) > best) { best = std::abs (r.getSample (0, i)); at = i; }
            check (at - 500 == q->getLatencySamples(), juce::String (sr) + " Hz os " + juce::String (os) + ": latency " + juce::String (at - 500) + " vs " + juce::String (q->getLatencySamples()));
        }
}

static void testLatencyAndNulls()
{
    std::cout << "Latency, bypass and Delta\n";
    for (int os : { 0, 1, 2, 3, 4, 5, 6 })
    {
        auto p = makeProcessor();
        setParam (*p, ids::oversampling, (float) os);
        p->applyPendingChanges();
        const int lat = p->getLatencySamples();
        // an impulse well below the threshold comes out exactly `latency` samples later
        juce::AudioBuffer<float> in (2, 16384);
        in.clear();
        in.setSample (0, 1000, 0.25f);
        in.setSample (1, 1000, 0.25f);
        const auto out = run (*p, in, 333);
        int peakAt = 0;
        float best = 0.0f;
        for (int i = 0; i < out.getNumSamples(); ++i)
            if (std::abs (out.getSample (0, i)) > best) { best = std::abs (out.getSample (0, i)); peakAt = i; }
        check (peakAt == 1000 + lat, "os " + juce::String (os) + ": impulse at " + juce::String (peakAt - 1000) + " vs latency " + juce::String (lat));
        std::cout << "  " << getOversamplingNames()[os] << " latency " << lat << " samples (" << juce::String (lat / 48.0, 2) << " ms)\n";
    }

    const auto in = music (48000.0, 3.0, 1.4f);
    // bypass = the dry signal, latency aligned
    {
        auto p = makeProcessor();
        setParam (*p, ids::threshold, -9.0f);
        setParam (*p, ids::bypass, 1.0f);
        const int lat = p->getLatencySamples();
        const auto out = run (*p, in);
        float err = 0.0f;
        for (int c = 0; c < 2; ++c)
            for (int i = 24000; i < in.getNumSamples(); ++i)
                err = juce::jmax (err, std::abs (out.getSample (c, i) - in.getSample (c, i - lat)));
        check (err < 1.0e-5f, "bypass nulls with the delayed input (" + juce::String (err) + ")");
    }
    // Delta + wet (with 1:1 and Out at 0: nothing to take off the output first) = dry
    {
        auto wet = makeProcessor(), del = makeProcessor();
        for (auto* p : { wet.get(), del.get() })
        {
            setParam (*p, ids::threshold, -9.0f);
            setParam (*p, ids::unityGain, 1.0f);
            setParam (*p, ids::balance, 60.0f);
        }
        setParam (*del, ids::delta, 1.0f);
        const int lat = wet->getLatencySamples();
        const auto a = run (*wet, in), b = run (*del, in);
        float err = 0.0f;
        for (int c = 0; c < 2; ++c)
            for (int i = 24000; i < in.getNumSamples(); ++i)
                err = juce::jmax (err, std::abs (a.getSample (c, i) + b.getSample (c, i) - in.getSample (c, i - lat)));
        check (err < 2.0e-3f, "wet + delta = dry (" + juce::String (err) + ")");
        check (peakDb (b, 24000) > -40.0f, "delta carries what was removed");
    }
}

/** Lookaheads for the tests: the ends, the four times of 0.2.8 and one in between. */
static constexpr float lookTimes[] { limits::lookaheadMin, 1.9f, 2.4f, 3.0f, 5.0f, limits::lookaheadMax };
static juce::String ms (float v) { return juce::String (v, 1) + " ms"; }

/** Delta alone: as loud as it was in the input, whatever the make-up, Out, 1:1, oversampling and Lookahead do; even while the
    threshold moves; what the meters show is what is played; and presets and A / B leave it and Bypass alone. */
static void testDelta()
{
    std::cout << "Delta: at the level of the input, without make-up\n";
    const auto in = music (48000.0, 3.0, 1.4f);
    auto make = [] (int os, float look, float threshold, bool unity, float out, bool delta, float balance = 60.0f)
    {
        auto p = makeProcessor();
        setParam (*p, ids::oversampling, (float) os);
        setParam (*p, ids::lookahead, look);
        p->applyPendingChanges();
        setParam (*p, ids::threshold, threshold);
        setParam (*p, ids::unityGain, unity ? 1.0f : 0.0f);
        setParam (*p, ids::output, out);
        setParam (*p, ids::balance, balance);
        setParam (*p, ids::delta, delta ? 1.0f : 0.0f);
        return p;
    };
    auto rmsDb = [] (const juce::AudioBuffer<float>& b) { return juce::Decibels::gainToDecibels (b.getRMSLevel (0, 24000, b.getNumSamples() - 24000)); };
    for (const float look : lookTimes)
    {
        float peak = 0.0f, rms = 0.0f;       // without oversampling
        for (int os = 0; os < limits::numOversampling; ++os)
        {
            const auto what = getOversamplingNames()[os] + ", " + ms (look);
            const auto b = run (*make (os, look, -9.0f, false, -1.0f, true), in), c = run (*make (os, look, -9.0f, true, -6.0f, true), in);
            float apart = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 4800; i < in.getNumSamples(); ++i) apart = juce::jmax (apart, std::abs (b.getSample (ch, i) - c.getSample (ch, i)));
            check (juce::exactlyEqual (apart, 0.0f), what + ": Delta is the same with the make-up, with 1:1 and at any Out");
            const float pk = peakDb (b, 24000), level = rmsDb (b);
            if (os == 0) { peak = pk; rms = level; }
            check (pk < peakDb (in) && pk > -6.0f && std::abs (pk - peak) < 1.5f && std::abs (level - rms) < 0.8f,
                   what + ": peak " + juce::String (pk, 2) + ", RMS " + juce::String (level, 2) + " dB, without oversampling " + juce::String (peak, 2) + ", " + juce::String (rms, 2));
        }
    }

    // the output without its make-up + Delta = the input, at every oversampling. Through EXT with the input as its own key: the same work
    // without the guard, which trims what the oversampling filters overshoot and is not in Delta
    for (const float look : lookTimes)
        for (int os = 0; os < limits::numOversampling; ++os)
        {
            dsp::EngineSettings s;
            s.hybrid.thresholdDb = -9.0f;
            s.hybrid.balance = 0.6f;
            s.outputDb = -1.0f;
            s.external = true;
            dsp::Engine wet, del;
            for (auto* e : { &wet, &del })
            {
                e->setOversampling (os);
                e->setLookahead (look);
                s.delta = e == &del;
                e->setSettings (s);
                e->prepare (48000.0, 256, 2);
            }
            const int lat = wet.getLatencySamples();
            float err = 0.0f;
            juce::AudioBuffer<float> a (2, 256), b (2, 256), key (2, 256);
            for (int pos = 0; pos + 256 <= 48000; pos += 256)
            {
                for (int c = 0; c < 2; ++c) for (auto* x : { &a, &b, &key }) x->copyFrom (c, 0, in, c, pos, 256);
                wet.process (a, &key, 256);
                del.process (b, &key, 256);
                for (int c = 0; c < 2; ++c)
                    for (int i = juce::jmax (0, 4800 - pos); i < 256; ++i)
                        err = juce::jmax (err, std::abs (a.getSample (c, i) * juce::Decibels::decibelsToGain (-8.0f) + b.getSample (c, i) - in.getSample (c, pos + i - lat)));
            }
            check (err < 1.0e-4f, getOversamplingNames()[os] + ", " + ms (look) + ": the output less 8 dB + Delta = the input (" + juce::String (err, 7) + ")");
        }

    // the threshold on the move, as fast as a hand drags it: Delta has no steps that the output at 1:1 doesn't have
    for (const float balance : { 0.0f, 50.0f, 100.0f })
    {
        juce::AudioBuffer<float> tone (2, 48000);
        for (int c = 0; c < 2; ++c) for (int i = 0; i < 48000; ++i) tone.setSample (c, i, 0.9f * std::sin (juce::MathConstants<float>::twoPi * 100.0f * (float) i / 48000.0f));
        auto steepest = [&] (float from, float to, bool delta)
        {
            auto p = make (0, 0, from, ! delta, 0.0f, delta, balance);
            juce::AudioBuffer<float> buf (2, 128);
            juce::MidiBuffer midi;
            float most = 0.0f, x1 = 0.0f, x2 = 0.0f;
            for (int pos = 0; pos + 128 <= 48000; pos += 128)
            {
                setParam (*p, ids::threshold, from + (to - from) * juce::jlimit (0.0f, 1.0f, (float) (pos - 12000) / 24000.0f));
                for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, tone, c, pos, 128);
                p->processBlock (buf, midi);
                for (int i = 0; i < 128; ++i)
                {
                    const float x = buf.getSample (0, i);
                    if (pos > 6000) most = juce::jmax (most, std::abs (x - 2.0f * x1 + x2));
                    x2 = std::exchange (x1, x);
                }
            }
            return most;
        };
        for (const auto [from, to] : { std::pair { -2.0f, -20.0f }, std::pair { -20.0f, -2.0f } })
        {
            const float delta = steepest (from, to, true), wet = steepest (from, to, false);
            check (delta < 1.15f * wet + 2.0e-4f, "the threshold moves to " + juce::String (to) + " dB at balance " + juce::String (balance) + ": Delta's steepest turn is "
                                                 + juce::String (delta, 5) + ", the output's " + juce::String (wet, 5));
        }
    }

    // the OUT meter reads what is played
    {
        auto p = make (0, 0, -9.0f, false, 0.0f, true);
        p->outputMeter.read();
        const auto out = run (*p, in);
        const auto peak = p->outputMeter.read().peak;       // once: reading starts it anew
        const float shown = juce::Decibels::gainToDecibels (juce::jmax (peak[0], peak[1]));
        check (std::abs (shown - peakDb (out)) < 0.01f && shown < peakDb (in), "the OUT meter shows Delta's peak: " + juce::String (shown, 2) + " dB, in " + juce::String (peakDb (in), 2));
    }

    // presets, A / B: both stay as they are, with Global Lock or without it; the session keeps them
    for (const bool on : { true, false })
        for (const bool lock : { true, false })
        {
            auto p = makeProcessor();
            const auto what = juce::String (on ? "on" : "off") + (lock ? ", Global Lock" : "");
            p->setGlobalLock (lock);
            auto both = [&] (bool now) { return (p->param (ids::delta).getValue() > 0.5f) == now && (p->param (ids::bypass).getValue() > 0.5f) == now; };
            auto set = [&] (bool now) { for (auto& id : { ids::delta, ids::bypass }) setParam (*p, id, now ? 1.0f : 0.0f); };
            set (on);
            p->presets.loadPreset (3);
            check (both (on), "a preset leaves Delta and Bypass alone: " + what);
            check (! p->presets.isModified(), "and is not changed by them: " + what);
            p->ab.select (1);
            set (! on);
            p->ab.select (0);
            check (both (! on), "so does A / B: " + what);
            juce::MemoryBlock saved;
            p->getStateInformation (saved);
            set (on);
            p->setStateInformation (saved.getData(), (int) saved.getSize());
            check (both (! on), "the session keeps them: " + what);
        }
}

static void testUnityAndGain()
{
    std::cout << "1:1, make-up, input gain\n";
    // a quiet sine (below threshold): 1:1 off raises it by -threshold, 1:1 on leaves it
    juce::AudioBuffer<float> in (2, 48000);
    for (int i = 0; i < 48000; ++i) { const float v = 0.1f * std::sin (0.05f * (float) i); in.setSample (0, i, v); in.setSample (1, i, v); }
    for (bool unity : { false, true })
    {
        auto p = makeProcessor();
        setParam (*p, ids::threshold, -6.0f);
        setParam (*p, ids::unityGain, unity ? 1.0f : 0.0f);
        const auto out = run (*p, in);
        const float gain = peakDb (out, 24000) - peakDb (in);
        check (std::abs (gain - (unity ? 0.0f : 6.0f)) < 0.05f, juce::String (unity ? "1:1" : "make-up") + " gain " + juce::String (gain, 3));
    }
    // 1:1 on: peaks land at threshold + out
    {
        auto p = makeProcessor();
        setParam (*p, ids::threshold, -6.0f);
        setParam (*p, ids::output, -2.0f);
        setParam (*p, ids::unityGain, 1.0f);
        const auto out = run (*p, music (48000.0, 3.0, 1.5f));
        const float pk = peakDb (out, 24000);
        check (pk <= -8.0f + 0.001f && pk > -8.5f, "1:1 peaks at threshold + out (" + juce::String (pk, 3) + ")");
    }
}

/** Distortion (dB) of a full-scale sine 6 dB over the threshold. */
static double thd (float bal, double hz, float lookahead = limits::lookaheadDefault)
{
    auto p = makeProcessor();
    setParam (*p, ids::lookahead, lookahead);
    p->applyPendingChanges();
    setParam (*p, ids::threshold, -6.0f);
    setParam (*p, ids::unityGain, 1.0f);
    setParam (*p, ids::balance, bal);
    juce::AudioBuffer<float> in (2, 48000);
    for (int i = 0; i < 48000; ++i)
    {
        const float v = (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / 48000.0);
        in.setSample (0, i, v);
        in.setSample (1, i, v);
    }
    const auto out = run (*p, in);
    // distortion: residual after removing the best-fit sine at hz (over the settled second half)
    double ss = 0, sc = 0, cc = 0, ys = 0, yc = 0, yy = 0;
    for (int i = 24000; i < 48000; ++i)
    {
        const double s = std::sin (juce::MathConstants<double>::twoPi * hz * i / 48000.0), c = std::cos (juce::MathConstants<double>::twoPi * hz * i / 48000.0);
        const double y = out.getSample (0, i);
        ss += s * s; sc += s * c; cc += c * c; ys += y * s; yc += y * c; yy += y * y;
    }
    const double det = ss * cc - sc * sc;
    const double a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
    const double fund = a * ys + b * yc;
    return 10.0 * std::log10 (juce::jmax (1.0e-20, (yy - fund) / fund));
}

static void testBalanceShape()
{
    std::cout << "Balance: limiting below 25 %, high frequencies clipped first, pure clipping at 100 %\n";
    for (double hz : { 100.0, 1000.0, 3000.0 })
    {
        const double t0 = thd (0.0f, hz), t25 = thd (25.0f, hz), t50 = thd (50.0f, hz), t100 = thd (100.0f, hz);
        std::cout << "  " << hz << " Hz THD: 0% " << juce::String (t0, 1) << ", 25% " << juce::String (t25, 1) << ", 50% "
                  << juce::String (t50, 1) << ", 100% " << juce::String (t100, 1) << " dB\n";
        check (t100 > t50 && t50 >= t0 - 1.0, "more balance, more clipping at " + juce::String (hz));
        check (std::abs (t25 - t0) < 1.0, "0..25 % is the same limiter at " + juce::String (hz));
    }
    check (thd (100.0f, 1000.0) > -20.0, "100 % clips");
    check (thd (0.0f, 1000.0) < -60.0, "0 % limits cleanly at 1 kHz");
    check (thd (50.0f, 300.0) < -45.0 && thd (50.0f, 3000.0) > -40.0, "50 %: clean low end, clipped highs");
}

static void testLookahead()
{
    std::cout << "Lookahead: latency, bypass and Delta aligned, the ceiling, and cleaner bass\n";
    // the hold: never shorter than the window, without a jump, and what 0.2.8 had at its four times
    for (int i = 1; i < 100; ++i)
    {
        const float a = (float) i / 10.0f, b = (float) (i + 1) / 10.0f, ha = dsp::HybridPlus::holdFor (a), hb = dsp::HybridPlus::holdFor (b);
        check (ha >= a && hb > ha && hb - ha < 0.4f, "the hold grows evenly at " + ms (a));
        check (juce::exactlyEqual (lookaheadOf (a + 0.00001f, 0), a) && juce::exactlyEqual (lookaheadOf (a - 0.00001f, 0), a), ms (a) + " is a clean value");
    }
    for (const auto& [window, hold] : { std::pair { 1.9f, 1.9f }, { 3.0f, 6.0f }, { 5.0f, 10.0f }, { 10.0f, 20.0f } })
        check (juce::exactlyEqual (dsp::HybridPlus::holdFor (window), hold), ms (window) + " holds as in 0.2.8");
    for (const float look : lookTimes)
    {
        for (const double sr : { 44100.0, 48000.0 })
            for (const int os : { 0, 2, 6 })
            {
                const auto what = ms (look) + ", " + getOversamplingNames()[os] + " at " + juce::String (sr);
                auto p = makeProcessor (sr);
                const int shortest = p->getLatencySamples();
                setParam (*p, ids::oversampling, (float) os);
                setParam (*p, ids::lookahead, look);
                p->applyPendingChanges();
                const int lat = p->getLatencySamples();
                juce::AudioBuffer<float> in (2, 8192);
                in.clear();
                for (int c = 0; c < 2; ++c) in.setSample (c, 1000, 0.25f);
                const auto out = run (*p, in, 333);
                int at = 0;
                for (int i = 0; i < out.getNumSamples(); ++i) if (std::abs (out.getSample (0, i)) > std::abs (out.getSample (0, at))) at = i;
                check (at - 1000 == lat, what + ": an impulse after " + juce::String (at - 1000) + " samples, latency " + juce::String (lat));
                if (os == 0) check (lat - shortest == juce::roundToInt (look * 0.001 * sr) - juce::roundToInt (1.9f * 0.001 * sr),
                                    what + ": only the window adds latency");
                // another instance prepared with the choice already set (a session that is loaded before playback)
                StMasterProcessor q;
                setParam (q, ids::oversampling, (float) os);
                setParam (q, ids::lookahead, look);
                q.setPlayConfigDetails (2, 2, sr, 512);
                q.prepareToPlay (sr, 512);
                check (q.getLatencySamples() == lat, what + ": the same latency when it is set before playback");
            }
    }

    const auto in = music (48000.0, 3.0, 1.6f);
    for (const float look : lookTimes)
    {
        const auto name = ms (look);
        auto make = [&] (float balance, int os = 0)
        {
            auto p = makeProcessor();
            setParam (*p, ids::lookahead, look);
            setParam (*p, ids::oversampling, (float) os);
            p->applyPendingChanges();
            setParam (*p, ids::threshold, -9.0f);
            setParam (*p, ids::balance, balance);
            return p;
        };
        auto nulls = [&] (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>* b, int lat)
        {
            float err = 0.0f;
            for (int c = 0; c < 2; ++c)
                for (int i = 24000; i < in.getNumSamples(); ++i)
                    err = juce::jmax (err, std::abs (a.getSample (c, i) + (b != nullptr ? b->getSample (c, i) : 0.0f) - in.getSample (c, i - lat)));
            return err;
        };
        auto p = make (40.0f);
        setParam (*p, ids::bypass, 1.0f);
        check (nulls (run (*p, in), nullptr, p->getLatencySamples()) < 1.0e-5f, name + ": bypass nulls with the delayed input");
        auto wet = make (40.0f), del = make (40.0f);
        for (auto* q : { wet.get(), del.get() }) setParam (*q, ids::unityGain, 1.0f);
        setParam (*del, ids::delta, 1.0f);
        const auto a = run (*wet, in), b = run (*del, in);
        check (nulls (a, &b, wet->getLatencySamples()) < 2.0e-3f, name + ": wet + delta = dry");
        for (const float balance : { 0.0f, 50.0f, 75.0f })
            for (const int os : { 0, 1 })
            {
                auto q = make (balance, os);
                setParam (*q, ids::output, -1.0f);
                const float pk = peakDb (run (*q, in), 48000);
                check (pk <= -1.0f + 0.001f && pk > -1.6f, name + ", balance " + juce::String (balance) + ", os " + juce::String (os) + ": peak " + juce::String (pk, 3) + " at the -1 dB ceiling");
            }
    }

    for (const float balance : { 0.0f, 50.0f })
        for (const double hz : { 41.0, 50.0, 100.0 })
        {
            double d[limits::lookaheadSteps.size()];
            juce::StringArray text;
            for (size_t i = 0; i < limits::lookaheadSteps.size(); ++i) { d[i] = thd (balance, hz, limits::lookaheadSteps[i]); text.add (juce::String (d[i], 1)); }
            const auto what = juce::String (hz) + " Hz, balance " + juce::String (balance) + ": " + text.joinIntoString (", ") + " dB";
            std::cout << "  " << what << "\n";
            check (d[1] < d[0] - 9.0 && d[2] < juce::jmax (d[1] - 15.0, -90.0) && d[3] < -90.0, "longer is cleaner at " + what);
        }
    check (std::abs (thd (100.0f, 50.0, 10.0f) - thd (100.0f, 50.0)) < 0.01, "pure clipping has no lookahead to lengthen");

    // presets: Global Lock keeps it, without the lock a preset that says nothing of it has the shortest
    auto p = makeProcessor();
    auto set = [] (StMasterProcessor& q, const juce::String& id) { return q.apvts.getRawParameterValue (id)->load(); };
    setParam (*p, ids::lookahead, 4.2f);
    p->presets.loadPreset (3);
    check (std::abs (set (*p, ids::lookahead) - 4.2f) < 1.0e-4f, "Global Lock keeps the lookahead");
    p->setGlobalLock (false);
    p->presets.loadPreset (4);
    check (std::abs (set (*p, ids::lookahead) - 1.9f) < 1.0e-4f, "without it a preset loads its own");
}

/** The list of four that 0.2.8 had: its sessions, its presets and a host that still automates it. And what a drag does to the latency. */
static void testLookaheadSteps()
{
    std::cout << "Lookahead: sessions, presets and automation of 0.2.8, and a value on the move\n";
    auto plain = [] (StMasterProcessor& p, const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); };
    auto latencyOf = [] (float look) { auto p = makeProcessor (44100.0); setParam (*p, ids::lookahead, look); p->applyPendingChanges(); return p->getLatencySamples(); };
    for (int step = 0; step < (int) limits::lookaheadSteps.size(); ++step)
    {
        const float want = limits::lookaheadSteps[(size_t) step];
        // a session as 0.2.8 wrote it: without the new parameter
        StMasterProcessor old;
        setParam (old, ids::lookaheadStep, (float) step);
        juce::MemoryBlock data;
        old.getStateInformation (data);
        auto xml = juce::AudioProcessor::getXmlFromBinary (data.getData(), (int) data.getSize());
        bool gone = false;
        std::function<void (juce::XmlElement&)> strip = [&] (juce::XmlElement& e)
        {
            for (auto* c = e.getFirstChildElement(); c != nullptr;)
            {
                auto* next = c->getNextElement();
                if (c->getStringAttribute ("id") == ids::lookahead) { e.removeChildElement (c, true); gone = true; }
                else strip (*c);
                c = next;
            }
        };
        if (xml != nullptr) strip (*xml);
        check (gone, "the session is one without the new parameter");
        if (! gone) return;
        juce::AudioProcessor::copyXmlToBinary (*xml, data);

        auto p = makeProcessor (44100.0);
        setParam (*p, ids::lookahead, 7.7f);
        p->setStateInformation (data.getData(), (int) data.getSize());
        check (std::abs (plain (*p, ids::lookahead) - want) < 1.0e-4f && plain (*p, ids::lookaheadStep) < 0.5f && juce::exactlyEqual (p->getLookaheadMs(), want),
               "a session of 0.2.8 with " + ms (want) + " has it in the new parameter (" + ms (plain (*p, ids::lookahead)) + ")");
        st::pumpMessages (0.05);                 // (the rest of loading a session; much less than a value on the move waits)
        check (p->getLatencySamples() == latencyOf (want), "... and its latency");
        // and on from there: saved and loaded again
        juce::MemoryBlock again;
        p->getStateInformation (again);
        StMasterProcessor q;
        q.setStateInformation (again.getData(), (int) again.getSize());
        check (juce::exactlyEqual (q.getLookaheadMs(), want) && plain (q, ids::lookaheadStep) < 0.5f, "... which a session of this version keeps");

        // automation of the old parameter wins, and the time that is set is back when it goes to its first entry
        setParam (*p, ids::lookahead, 4.2f);
        setParam (*p, ids::lookaheadStep, (float) step);
        p->applyPendingChanges();
        check (juce::exactlyEqual (p->getEngine().getLookahead(), step == 0 ? 4.2f : want), "the old parameter at " + ms (want));
        setParam (*p, ids::lookaheadStep, 0.0f);
        p->applyPendingChanges();
        check (juce::exactlyEqual (p->getEngine().getLookahead(), 4.2f), "... and back at its first entry");
    }

    // on the move nothing is prepared anew; at rest it is, once
    auto p = makeProcessor();
    const int before = p->getLatencySamples();
    for (int i = 0; i < 12; ++i)
    {
        setParam (*p, ids::lookahead, 2.0f + 0.5f * (float) i);
        st::pumpMessages (0.05);
        check (p->getLatencySamples() == before, "the latency waits while the value moves (" + juce::String (i) + ")");
    }
    for (int i = 0; i < 100 && p->getLatencySamples() == before; ++i) st::pumpMessages (0.02);
    check (juce::exactlyEqual (p->getEngine().getLookahead(), 7.5f) && p->getLatencySamples() - before == juce::roundToInt (7.5 * 48.0) - juce::roundToInt (1.9 * 48.0), "at rest the engine has it (" + ms (p->getEngine().getLookahead()) + ")");

    // typing: numbers with and without a unit, and nothing outside the range
    auto& param = p->param (ids::lookahead);
    auto typed = [&] (const juce::String& text) { const auto v = st::params::readValue (param, text); return v.has_value() ? param.convertFrom0to1 (*v) : -1.0f; };
    check (std::abs (typed ("4.2") - 4.2f) < 1.0e-4f && std::abs (typed ("2.35 ms") - 2.4f) < 0.06f && std::abs (typed ("50") - 10.0f) < 1.0e-4f && std::abs (typed ("0") - 0.1f) < 1.0e-4f,
           "typed: " + ms (typed ("4.2")) + ", " + ms (typed ("2.35 ms")) + ", " + ms (typed ("50")) + ", " + ms (typed ("0")));
    check (param.getCurrentValueAsText() == "7.5 ms" && std::abs (param.convertFrom0to1 (param.getDefaultValue()) - 1.9f) < 1.0e-4f, "shown with its unit, and 1.9 ms by default");
}

static void testLinks()
{
    std::cout << "Stereo links\n";
    // left gets a loud burst, right is quiet: with no link the right channel is untouched
    juce::AudioBuffer<float> in (2, 48000);
    for (int i = 0; i < 48000; ++i)
    {
        const float s = 0.2f * std::sin (0.03f * (float) i);
        in.setSample (0, i, (i > 20000 && i < 22400) ? 4.0f * s : s);
        in.setSample (1, i, s);
    }
    auto rightGr = [&] (float t, float s)
    {
        auto p = makeProcessor();
        setParam (*p, ids::threshold, -6.0f);
        setParam (*p, ids::unityGain, 1.0f);
        setParam (*p, ids::balance, 0.0f);
        setParam (*p, ids::transientLink, t);
        setParam (*p, ids::sustainLink, s);
        const auto out = run (*p, in);
        return peakDb (out, 20000, 26000) - 0.0f;   // compare with the input below
    };
    const float inR = juce::Decibels::gainToDecibels (in.getMagnitude (1, 20000, 6000));
    const float none = rightGr (0.0f, 0.0f) - inR;
    const float full = rightGr (100.0f, 100.0f) - inR;
    juce::ignoreUnused (none);
    // peakDb covers both channels; measure the right one directly
    auto rightOnly = [&] (float t, float s)
    {
        auto p = makeProcessor();
        setParam (*p, ids::threshold, -6.0f);
        setParam (*p, ids::unityGain, 1.0f);
        setParam (*p, ids::balance, 0.0f);
        setParam (*p, ids::transientLink, t);
        setParam (*p, ids::sustainLink, s);
        const auto out = run (*p, in);
        const int lat = p->getLatencySamples();
        float minRatio = 1.0f;
        for (int i = 20000; i < 23000; ++i)
            if (std::abs (in.getSample (1, i)) > 0.05f)
                minRatio = juce::jmin (minRatio, std::abs (out.getSample (1, i + lat)) / std::abs (in.getSample (1, i)));
        return juce::Decibels::gainToDecibels (minRatio);
    };
    const float r0 = rightOnly (0.0f, 0.0f), r100 = rightOnly (100.0f, 100.0f);
    check (r0 > -0.05f, "unlinked: the quiet side is untouched (" + juce::String (r0, 2) + " dB)");
    check (r100 < -3.5f, "linked: the quiet side follows (" + juce::String (r100, 2) + " dB)");
    const float rT = rightOnly (100.0f, 0.0f), rS = rightOnly (0.0f, 100.0f);
    check (rT < -0.5f && rS < -0.5f && rT > r100 - 0.01f && rS > r100 - 0.01f,
           "each link moves part of it (transients " + juce::String (rT, 2) + ", sustain " + juce::String (rS, 2) + ")");
    juce::ignoreUnused (full);
}

static void testDither()
{
    std::cout << "Dither\n";
    // silence stays silent; quiet audio gets dither at the right level; never above the ceiling
    juce::AudioBuffer<float> in (2, 96000);
    in.clear();
    for (int i = 0; i < 24000; ++i) { const float v = 0.001f * std::sin (0.01f * (float) i); in.setSample (0, i, v); in.setSample (1, i, v); }
    for (int shaping = 0; shaping < 4; ++shaping)
    {
        auto p = makeProcessor();
        setParam (*p, ids::dither, 1.0f);   // 16 bit
        setParam (*p, ids::noiseShaping, (float) shaping);
        const auto out = run (*p, in);
        const int lat = p->getLatencySamples();
        // quantised to the 16-bit grid
        bool onGrid = true;
        for (int i = 0; i < 20000; ++i)
        {
            const float q = out.getSample (0, i + lat) * 32768.0f;
            onGrid &= std::abs (q - std::round (q)) < 1.0e-3f;
        }
        check (onGrid, "16-bit output is on the grid (shaping " + juce::String (shaping) + ")");
        // silence after half a second of silence
        float tail = 0.0f;
        for (int i = 24000 + lat + 24500; i < 96000; ++i) tail = juce::jmax (tail, std::abs (out.getSample (0, i)));
        check (tail == 0.0f, "dither stops in silence (shaping " + juce::String (shaping) + ")");
    }
    // ceiling with dither
    {
        auto p = makeProcessor();
        setParam (*p, ids::threshold, -6.0f);
        setParam (*p, ids::output, -0.3f);
        setParam (*p, ids::dither, 1.0f);
        setParam (*p, ids::noiseShaping, 3.0f);
        const auto out = run (*p, music (48000.0, 3.0, 1.5f));
        check (peakDb (out, 24000) <= -0.3f + 0.0001f, "dither never exceeds the ceiling (" + juce::String (peakDb (out, 24000), 4) + ")");
    }
}

static void testLoudness()
{
    std::cout << "Loudness (BS.1770-4 / EBU Tech 3342)\n";
    // EBU Tech 3341 case: stereo 1 kHz sine at -23 dBFS -> -23.0 LUFS
    auto sine = [] (double seconds, float db)
    {
        juce::AudioBuffer<float> b (2, (int) (48000 * seconds));
        const float a = juce::Decibels::decibelsToGain (db);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float v = a * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * i / 48000.0);
            b.setSample (0, i, v);
            b.setSample (1, i, v);
        }
        return b;
    };
    {
        dsp::LoudnessMeter m;
        m.prepare (48000.0, 2);
        const auto b = sine (20.0, -23.0f);
        m.push (b.getArrayOfReadPointers(), 2, b.getNumSamples());
        m.poll();
        check (std::abs (m.getIntegrated() + 23.0f) < 0.1f, "1 kHz -23 dBFS -> " + juce::String (m.getIntegrated(), 2) + " LUFS");
        check (std::abs (m.getShortTerm() + 23.0f) < 0.1f, "short-term " + juce::String (m.getShortTerm(), 2));
        check (std::abs (m.getTruePeakDb() + 23.0f) < 0.2f, "true peak " + juce::String (m.getTruePeakDb(), 2));
    }
    // Tech 3342 case 1: 20 s at -20 dBFS then 20 s at -30 dBFS -> LRA 10 LU
    {
        dsp::LoudnessMeter m;
        m.prepare (48000.0, 2);
        const auto a = sine (20.0, -20.0f), b = sine (20.0, -30.0f);
        m.push (a.getArrayOfReadPointers(), 2, a.getNumSamples());
        m.poll();
        m.push (b.getArrayOfReadPointers(), 2, b.getNumSamples());
        m.poll();
        check (std::abs (m.getRange() - 10.0f) < 1.0f, "LRA " + juce::String (m.getRange(), 2) + " LU (want 10)");
    }
    // reset clears
    {
        dsp::LoudnessMeter m;
        m.prepare (48000.0, 2);
        const auto a = sine (5.0, -20.0f);
        m.push (a.getArrayOfReadPointers(), 2, a.getNumSamples());
        m.poll();
        m.reset();
        m.poll();
        check (m.getIntegrated() <= dsp::LoudnessMeter::silence, "reset clears the integrated loudness");
    }
    // penalties
    {
        const auto& sp = dsp::getStreamingServices()[0];   // Spotify, turns up
        check (std::abs (dsp::penaltyFor (sp, -8.0f, -0.5f) + 6.0f) < 0.01f, "Spotify turns -8 LUFS down 6 dB");
        check (std::abs (dsp::penaltyFor (sp, -18.0f, -4.0f) - 3.0f) < 0.01f, "Spotify turns a quiet track up only to -1 dBTP");
        check (dsp::penaltyFor (dsp::getStreamingServices()[1], -20.0f, -6.0f) == 0.0f, "Apple never turns up");
    }
}

static void testStress()
{
    std::cout << "Stress: odd blocks, mono, side chain, state, CPU\n";
    const auto in = music (48000.0, 2.0, 1.5f);
    for (int block : { 1, 7, 63, 64, 65, 333, 2048 })
    {
        auto p = makeProcessor (48000.0, block);
        setParam (*p, ids::threshold, -6.0f);
        setParam (*p, ids::oversampling, 2.0f);
        p->applyPendingChanges();
        const auto out = run (*p, in, block);
        check (allFinite (out) && peakDb (out, 24000) <= 0.001f, "block " + juce::String (block));
    }
    // mono
    {
        auto p = std::make_unique<StMasterProcessor>();
        p->setPlayConfigDetails (1, 1, 44100.0, 256);
        p->prepareToPlay (44100.0, 256);
        setParam (*p, ids::threshold, -6.0f);
        juce::AudioBuffer<float> m (1, in.getNumSamples());
        m.copyFrom (0, 0, in, 0, 0, in.getNumSamples());
        const auto out = run (*p, m, 256);
        check (allFinite (out) && peakDb (out, 22050) <= 0.001f, "mono at 44.1 kHz");
    }
    // external side chain (engine level): a silent key leaves the main signal alone, a loud key ducks it
    for (bool loudKey : { false, true })
    {
        dsp::Engine e;
        dsp::EngineSettings es;
        es.hybrid.thresholdDb = -12.0f;
        es.unityGain = true;
        es.external = true;
        e.setSettings (es);
        e.prepare (48000.0, 64, 2);
        juce::AudioBuffer<float> mainBuf (2, 64), key (2, 64);
        float outPeak = 0.0f;
        for (int k = 0; k < 1500; ++k)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 64; ++i)
                {
                    mainBuf.setSample (c, i, in.getSample (c, (k * 64 + i) % in.getNumSamples()));
                    key.setSample (c, i, loudKey ? 0.9f * std::sin (0.02f * (float) (k * 64 + i)) : 0.0f);
                }
            e.process (mainBuf, &key, 64);
            if (k > 100) outPeak = juce::jmax (outPeak, mainBuf.getMagnitude (0, 0, 64));
        }
        const float db = juce::Decibels::gainToDecibels (outPeak);
        if (loudKey) check (db < -6.0f, "EXT: a loud key ducks the main signal (" + juce::String (db, 2) + ")");
        else         check (db > -3.0f, "EXT: a silent key leaves the main signal alone (" + juce::String (db, 2) + ")");
    }
    {
        auto p = makeProcessor();
        // also in the texts that only this plug-in reads
        auto typed = [&] (const juce::String& id, const char* text) { auto& prm = p->param (id); return prm.convertFrom0to1 (prm.getValueForText (text)); };
        check (std::abs (typed (ids::balance, "12,5 %") - 12.5f) < 0.06f
               && std::abs (typed (ids::smooth, "1,5") - 1.5f) < 0.01f
               && std::abs (typed (ids::threshold, "4,5") + 4.5f) < 0.01f, "typed values take a decimal comma");
    }
    // state round trip
    {
        auto a = makeProcessor(), b = makeProcessor();
        setParam (*a, ids::balance, 77.0f);
        setParam (*a, ids::smooth, 1.2f);
        setParam (*a, ids::dither, 3.0f);
        juce::MemoryBlock mb;
        a->getStateInformation (mb);
        b->setStateInformation (mb.getData(), (int) mb.getSize());
        check (std::abs (b->param (ids::balance).convertFrom0to1 (b->param (ids::balance).getValue()) - 77.0f) < 0.1f, "state round trip");
    }
    // Global Lock: a preset keeps threshold and out
    {
        auto p = makeProcessor();
        setParam (*p, ids::threshold, -11.0f);
        setParam (*p, ids::output, -1.0f);
        for (int i = 0; i < (int) p->presets.getPresets().size(); ++i)
            if (p->presets.getPresets()[(size_t) i].name == "Pure Clipper") p->presets.loadPreset (i);
        const float t = p->param (ids::threshold).convertFrom0to1 (p->param (ids::threshold).getValue());
        const float b = p->param (ids::balance).convertFrom0to1 (p->param (ids::balance).getValue());
        check (std::abs (t + 11.0f) < 0.01f && std::abs (b - 100.0f) < 0.1f, "Global Lock keeps threshold, loads balance");
        p->setGlobalLock (false);
        for (int i = 0; i < (int) p->presets.getPresets().size(); ++i)
            if (p->presets.getPresets()[(size_t) i].name == "Pure Clipper") p->presets.loadPreset (i);
        const float t2 = p->param (ids::threshold).convertFrom0to1 (p->param (ids::threshold).getValue());
        check (std::abs (t2 + 2.0f) < 0.01f, "Global Lock off loads the threshold");
    }
    // CPU
    for (int os : { 0, 2, 4, 6 })
    {
        auto p = makeProcessor();
        setParam (*p, ids::oversampling, (float) os);
        p->applyPendingChanges();
        setParam (*p, ids::threshold, -8.0f);
        setParam (*p, ids::truePeak, 1.0f);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        run (*p, in);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::cout << "  CPU " << getOversamplingNames()[os] << ": " << juce::String (100.0 * ms / 2000.0, 2) << " % of real time\n";
    }
}

//==============================================================================
static int render (const juce::StringArray& args)
{
    const int at = args.indexOf ("--render");
    juce::File inFile (args[at + 1]), outFile (args[at + 2]);
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> rd (wav.createReaderFor (new juce::FileInputStream (inFile), true));
    if (rd == nullptr) { std::cout << "can't read " << inFile.getFullPathName() << "\n"; return 1; }
    const int len = (int) rd->lengthInSamples;
    juce::AudioBuffer<float> in (2, len);
    rd->read (&in, 0, len, 0, true, true);
    auto p = makeProcessor (rd->sampleRate, 512);
    for (int i = at + 3; i < args.size(); ++i)
    {
        const auto id = args[i].upToFirstOccurrenceOf ("=", false, false);
        const float v = args[i].fromFirstOccurrenceOf ("=", false, false).getFloatValue();
        if (p->apvts.getParameter (id) == nullptr) { std::cout << "no parameter " << id << "\n"; continue; }
        setParam (*p, id, v);
    }
    p->applyPendingChanges();
    const int lat = p->getLatencySamples();
    juce::AudioBuffer<float> padded (2, len + lat);
    padded.clear();
    for (int c = 0; c < 2; ++c) padded.copyFrom (c, 0, in, c, 0, len);
    const auto out = run (*p, padded);
    juce::AudioBuffer<float> aligned (2, len);
    for (int c = 0; c < 2; ++c) aligned.copyFrom (c, 0, out, c, lat, len);
    outFile.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (outFile), rd->sampleRate, 2, 32, {}, 0));
    w->writeFromAudioSampleBuffer (aligned, 0, len);
    std::cout << "latency " << lat << ", wrote " << outFile.getFullPathName() << "\n";
    return 0;
}

// Double-click types a value, Cmd (Ctrl on Windows) click resets, on every control that holds a number.
static void testGestures()
{
    auto p = makeProcessor();
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    const int tried = st::testing::checkGestures (*ed, [] (bool ok, const juce::String& what) { if (! ok) check (false, what); });
    check (tried > 5, "gestures on every knob and value");
    std::cout << "  gestures: " << tried << " knobs and values type on double-click and reset on Cmd-click\n";
}

/** The threshold line in the display: it follows the pointer, Shift is fine at any moment, one turn of the wheel is one step
    back; and the Delta button beside it. */
static void testDisplay()
{
    std::cout << "The threshold and Delta in the display\n";
    auto p = makeProcessor();
    setParam (*p, ids::threshold, -10.0f);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    auto& d = dynamic_cast<StMasterEditor&> (*ed).getDisplay();
    const float pxPerDb = d.getPlot().getHeight() / WaveDisplay::dbRange;
    auto event = [&d] (juce::Point<float> at, juce::Point<float> from, int mods = 0)
    {
        return st::testing::mouseEvent (d, from, 1, mods).withNewPosition (at);
    };
    auto isAt = [&] (float db, const juce::String& what) { check (std::abs (p->getThresholdDb() - db) < 0.011f, what + ": " + juce::String (p->getThresholdDb(), 2) + " dB, not " + juce::String (db, 2)); };
    const juce::Point<float> line (500.0f, d.dbToY (-10.0f));

    d.mouseDown (event (line, line));
    d.mouseDrag (event (line.translated (0.0f, 4.0f * pxPerDb), line));
    isAt (-14.0f, "the line follows the pointer");
    d.mouseDrag (event (line.translated (0.0f, 9.0f * pxPerDb), line, juce::ModifierKeys::shiftModifier));
    isAt (-15.0f, "Shift is fine, without a jump");
    d.mouseDrag (event (line.translated (0.0f, 8.0f * pxPerDb), line));
    isAt (-14.0f, "and let go in the middle of the drag");
    d.mouseUp (event (line.translated (0.0f, 8.0f * pxPerDb), line));

    const juce::Point<float> now (500.0f, d.dbToY (-14.0f));
    auto wheel = [&] (float x, float y, int mods = 0, bool inertial = false)
    {
        juce::MouseWheelDetails w {};
        w.deltaX = x; w.deltaY = y; w.isInertial = inertial;
        d.mouseWheelMove (event (now, now, mods), w);
    };
    p->undoManager.clearUndoHistory();
    d.mouseMove (event (now, now));
    for (int i = 0; i < 5; ++i) wheel (0.0f, 0.2f);
    isAt (-13.0f, "five notches up, also once the line has left the pointer");
    wheel (0.0f, -0.2f);
    isAt (-13.2f, "one down");
    wheel (0.2f, 0.0f, juce::ModifierKeys::shiftModifier);
    isAt (-13.15f, "with Shift, which a Mac turns sideways");
    wheel (0.0f, 0.2f, 0, true);
    isAt (-13.15f, "nothing after the fingers left the trackpad");
    p->undoManager.undo();
    isAt (-14.0f, "the whole turn is one step back");

    auto delta = [&] { return p->apvts.getRawParameterValue (ids::delta)->load() > 0.5f; };
    for (const float x : { 100.0f, 135.0f })     // the headphones, the word
    {
        const juce::Point<float> at (x, d.dbToY (p->getThresholdDb()));
        d.mouseDown (event (at, at)); d.mouseUp (event (at, at));
        check (delta(), "a click on Delta switches it on");
        d.mouseDown (event (at, at)); d.mouseUp (event (at, at));
        check (! delta(), "and off again");
        const float before = p->getThresholdDb();
        d.mouseDown (event (at, at));
        d.mouseDrag (event (at.translated (0.0f, pxPerDb), at));
        check (delta(), "it can be heard while it is held");
        isAt (before - 1.0f, "dragging while holding Delta moves the threshold");
        d.mouseUp (event (at.translated (0.0f, pxPerDb), at));
        check (! delta(), "letting go ends it");
    }

    // anywhere along the line, and on its readout: typed, reset, and the menu on a right-click (asked for from the host, never opened)
    struct Host : juce::AudioProcessorEditorHostContext
    {
        std::unique_ptr<juce::HostProvidedContextMenu> getContextMenuForParameter (const juce::AudioProcessorParameter* q) const override { asked = q; return {}; }
        mutable const juce::AudioProcessorParameter* asked = nullptr;
    };
    for (const float x : { 20.0f, 50.0f, 160.0f, 500.0f, d.getPlot().getRight() - 50.0f })
    {
        const auto where = " at " + juce::String (x);
        for (const int mod : { (int) juce::ModifierKeys::commandModifier, (int) juce::ModifierKeys::altModifier })
        {
            setParam (*p, ids::threshold, -7.0f);
            const juce::Point<float> at (x, d.dbToY (-7.0f));
            st::testing::click (d, at, mod);
            isAt (0.0f, "Cmd- or Alt-click resets the line" + where);
            d.mouseDoubleClick (st::testing::mouseEvent (d, { x, d.dbToY (0.0f) }, 2, mod));
            check (st::testing::openField (d) == nullptr, "two quick resets open no field" + where);
        }
        setParam (*p, ids::threshold, -7.0f);
        st::testing::doubleClick (d, { x, d.dbToY (-7.0f) + 3.0f });
        auto* field = st::testing::openField (d);
        check (field != nullptr, "double-click opens the field" + where);
        if (field != nullptr) { field->setText ("12.5", false); field->onReturnKey(); st::pumpMessages (0.02); }
        isAt (-12.5f, "and the typed value counts" + where);
    }
    st::testing::doubleClick (d, { 100.0f, d.dbToY (-12.5f) });
    check (st::testing::openField (d) == nullptr && ! delta(), "a double-click on Delta types nothing and ends where it began");
    st::testing::doubleClick (d, { 500.0f, d.dbToY (-12.5f) + 30.0f });
    check (st::testing::openField (d) == nullptr, "nor does one beside the line");
   #if JUCE_MAC                                                       // (elsewhere a menu opens at once)
    for (const float x : { 50.0f, 500.0f, 100.0f, 501.0f })          // the readout, the line, Delta, beside it
    {
        auto other = makeProcessor();
        setParam (*other, ids::threshold, -12.5f);
        std::unique_ptr<juce::AudioProcessorEditor> window (other->createEditor());
        auto& display = dynamic_cast<StMasterEditor&> (*window).getDisplay();
        Host context;
        window->setHostContext (&context);
        const auto now = juce::Time::getCurrentTime();
        const juce::Point<float> at (x, display.dbToY (-12.5f) + (x > 500.0f ? 30.0f : 0.0f));
        const juce::MouseEvent right (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::rightButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                      &display, &display, now, at, now, 1, false);
        display.mouseDown (right);
        display.mouseDrag (right.withNewPosition (at.translated (0.0f, 20.0f)));
        display.mouseUp (right);
        const juce::AudioProcessorParameter* expected = x > 500.0f ? nullptr : &other->param (juce::exactlyEqual (x, 100.0f) ? ids::delta : ids::threshold);
        check (context.asked == expected && std::abs (other->getThresholdDb() + 12.5f) < 0.011f && other->param (ids::delta).getValue() < 0.5f,
               "a right-click opens the menu of what is there and moves nothing, at " + juce::String (x));
        window.reset();             // before the message that would open it
        st::pumpMessages (0.02);
    }
   #endif
    setParam (*p, ids::threshold, -14.0f);

    // the history: what is only listened to is no step, a click is one of its own
    auto settle = [&] { p->apvts.copyState(); p->undoManager.clearUndoHistory(); };
    auto steps = [&] { return p->undoManager.getUndoDescriptions().size(); };
    auto press = [&] (juce::Point<float> at, float by, double held)
    {
        d.mouseDown (event (at, at));
        if (held > 0.0) st::pumpMessages (held);
        if (by > 0.0f) d.mouseDrag (event (at.translated (0.0f, by), at));
        d.mouseUp (event (at.translated (0.0f, by), at));
    };
    auto onDelta = [&] { return juce::Point<float> (100.0f, d.dbToY (p->getThresholdDb())); };
    settle();
    press (onDelta(), 0.0f, 0.5);
    st::pumpMessages (0.3);
    check (! delta() && steps() == 0, "Delta that was held is no step back");
    const float start = p->getThresholdDb();
    press ({ 500.0f, d.dbToY (start) }, pxPerDb, 0.0);
    press (onDelta(), 0.0f, 0.0);
    check (delta() && steps() == 2, "a click on it after a drag is the second step: " + juce::String (steps()));
    p->undoLastStep();
    check (! delta(), "undo switches it off");
    isAt (start - 1.0f, "and leaves the threshold");
    p->undoLastStep();
    isAt (start, "which the next one takes back");

    // the window closes in the middle of it
    struct Gestures : juce::AudioProcessorParameter::Listener
    {
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starts) override { open += starts ? 1 : -1; }
        int open = 0;
    } host;
    auto& q = p->param (ids::threshold);
    q.addListener (&host);
    const auto at = onDelta();
    d.mouseDown (event (at, at));
    d.mouseDrag (event (at.translated (0.0f, pxPerDb), at));
    const bool was = delta() && host.open == 1;
    ed.reset();
    check (was && ! delta() && host.open == 0, "the window closes while Delta is held and dragged: it is off again, and the host hears the end of the drag");
    q.removeListener (&host);
}

/** The wheel as it comes from the system, through the window: after every event JUCE reports the resting mouse once more, and the
    line moves away from under it. All notches still reach the threshold, and a mouse that has gone elsewhere turns nothing. The
    window is on no screen: Windows reports the real pointer to one that opens under it, and the wheel would be let go. */
static void testWheelAtRest()
{
    std::cout << "The wheel under a resting mouse\n";
    auto p = makeProcessor();
    st::testing::Window window;
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    window.setSize (ed->getWidth(), ed->getHeight());
    window.addAndMakeVisible (*ed);
    auto& d = dynamic_cast<StMasterEditor&> (*ed).getDisplay();
    constexpr auto mouse = juce::MouseInputSource::InputSourceType::mouse;
    auto turn = [&] (juce::Point<float> at, int notches, int mods = 0)
    {
        const juce::ScopedValueSetter<juce::ModifierKeys> keys (juce::ModifierKeys::currentModifiers, juce::ModifierKeys (mods));
        const auto place = ed->getLocalPoint (&d, at);
        for (int i = 0; i < std::abs (notches); ++i)
        {
            const auto shaken = place.translated ((float) (i % 3) - 1.0f, 0.0f);           // a hand is never quite still
            ed->getPeer()->handleMouseWheel (mouse, shaken, juce::Time::currentTimeMillis(), { 0.0f, notches > 0 ? 0.25f : -0.25f, false, false, false });
            st::pumpMessages (0.002);
            d.tick (1.0 / 60.0);
        }
    };
    auto all = [&p] { std::vector<float> v; for (auto* q : p->getParameters()) v.push_back (q->getValue()); return v; };
    auto is = [&] (const std::vector<float>& before, float db, const juce::String& what)
    {
        int others = 0;
        for (int i = 0; i < p->getParameters().size(); ++i)
            others += p->getParameters()[i] != &p->param (ids::threshold) && ! juce::exactlyEqual (p->getParameters()[i]->getValue(), before[(size_t) i]) ? 1 : 0;
        check (std::abs (p->getThresholdDb() - db) < 0.011f && others == 0, what + ": " + juce::String (p->getThresholdDb(), 2) + " dB, not " + juce::String (db, 2) + ", " + juce::String (others) + " others");
    };
    using M = juce::ModifierKeys;
    for (auto [mods, size, name] : { std::tuple { 0, 1.0f, "" }, { (int) M::shiftModifier, 0.25f, " with Shift" }, { (int) M::commandModifier, 1.0f, " with Cmd" }, { (int) M::altModifier, 1.0f, " with Alt" } })
        for (float x : { 500.0f, 50.0f })        // the line, the readout
            for (int way : { 1, -1 })
            {
                const float from = way > 0 ? -14.0f : -1.0f;
                setParam (*p, ids::threshold, from);
                st::WheelTurn::endAny();
                const auto before = all();
                turn ({ x, d.dbToY (from) }, 60 * way, mods);
                is (before, from + 12.0f * size * (float) way, "60 notches " + juce::String (way > 0 ? "up" : "down") + " at " + juce::String (x) + name);
            }

    // the menus that change the latency leave the wheel alone
    int menus = 0;
    std::function<void (juce::Component&)> visit = [&] (juce::Component& c)
    {
        if (auto* menu = dynamic_cast<st::ParameterControl*> (&c); menu != nullptr && (dynamic_cast<st::Dropdown*> (&c) != nullptr || dynamic_cast<LookaheadBox*> (&c) != nullptr))
        {
            const auto values = all();
            turn (d.getLocalPoint (menu, menu->getLocalBounds().toFloat().getCentre()), -3);
            check (all() == values, menu->getParameter().getName (32) + " leaves the wheel alone");
            ++menus;
        }
        for (auto* child : c.getChildren()) visit (*child);
    };
    visit (*ed);
    check (menus == 2, "these are Oversampling and Lookahead");

    setParam (*p, ids::threshold, -6.0f);
    st::WheelTurn::endAny();
    const auto before = all();
    const juce::Point<float> start (500.0f, d.dbToY (-6.0f));
    turn (start, -20);
    is (before, -10.0f, "20 notches down");
    for (int i = 1; i <= 12; ++i) ed->getPeer()->handleMouseEvent (mouse, ed->getLocalPoint (&d, start.translated (0.0f, (float) -i)), {}, 0.0f, 0.0f, juce::Time::currentTimeMillis());
    turn (start.translated (0.0f, -12.0f), 3);
    is (before, -10.0f, "the mouse has left: nothing turns");
    const auto line = start.withY (d.dbToY (-10.0f));
    for (float y = start.y - 12.0f; y < line.y - 3.0f; y += 1.0f) ed->getPeer()->handleMouseEvent (mouse, ed->getLocalPoint (&d, start.withY (y)), {}, 0.0f, 0.0f, juce::Time::currentTimeMillis());
    turn (line.translated (0.0f, -3.0f), -1);
    is (before, -10.2f, "back on the line it turns at once");
}

/** The field over the readout: what was not typed changes nothing. */
static void testTypedThreshold()
{
    auto p = makeProcessor();
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    auto& d = dynamic_cast<StMasterEditor&> (*ed).getDisplay();
    auto steps = [&] { return p->undoManager.getUndoDescriptions().size(); };
    auto& q = p->param (ids::threshold);
    enum class End { enter, press, escape, focus, wheel };
    auto type = [&] (const char* text, End end)
    {
        setParam (*p, ids::threshold, -6.0f);
        p->apvts.copyState();
        p->undoManager.clearUndoHistory();
        st::testing::doubleClick (d, { 50.0f, d.dbToY (-6.0f) });
        auto* field = st::testing::openField (d);
        check (field != nullptr && field->getText() == "-6.00", "the field shows the threshold");
        if (field == nullptr) return;
        if (text != nullptr) field->setText (text, false);
        const juce::Point<float> away (500.0f, 20.0f);
        if (end == End::enter) field->onReturnKey();
        else if (end == End::escape) field->onEscapeKey();
        else if (end == End::focus) field->onFocusLost();
        else if (end == End::press) { const auto e = st::testing::mouseEvent (d, away); d.mouseDown (e); d.mouseUp (e); }
        else d.mouseWheelMove (st::testing::mouseEvent (d, { 500.0f, d.dbToY (-6.0f) }), { 0.0f, 0.25f, false, false, false });
        st::pumpMessages (0.05);
        check (st::testing::openField (d) == nullptr, "and goes");
    };
    auto is = [&] (float db, int count, const juce::String& what)
    {
        check (std::abs (p->getThresholdDb() - db) < 0.0011f && steps() == count, what + ": " + juce::String (p->getThresholdDb(), 3) + " dB, " + juce::String (steps()) + " steps");
    };
    for (auto end : { End::enter, End::press, End::escape, End::focus })
    {
        const auto how = " (" + juce::String ((int) end) + ")";
        const bool counts = end != End::escape;
        type (nullptr, end);  is (-6.0f, 0, "only looked at" + how);
        type ("", end);       is (-6.0f, 0, "emptied" + how);
        type ("loud", end);   is (-6.0f, 0, "a word" + how);
        type ("7.5", end);    is (counts ? -7.5f : -6.0f, counts ? 1 : 0, "typed" + how);
    }
    type ("7.5", End::wheel);
    is (-7.3f, 2, "typed, then a notch of the wheel");

    // moved by the host while the field is open: what nobody typed does not take it back
    st::testing::doubleClick (d, { 50.0f, d.dbToY (p->getThresholdDb()) });
    q.setValueNotifyingHost (q.convertTo0to1 (-20.0f));
    d.tick (1.0 / 60.0);
    if (auto* field = st::testing::openField (d)) field->onReturnKey();
    check (std::abs (p->getThresholdDb() + 20.0f) < 0.011f, "automation under an open field stays");
}

/** The levels' picture only computes what it has to: it must look like the plain version, which computes every pixel. */
static void testPicture()
{
    std::cout << "The levels' picture against the plain one\n";
    struct Canvas : juce::Component
    {
        std::function<void (juce::Graphics&, const juce::Component&)> draw;
        void paint (juce::Graphics& g) override { draw (g, *this); }
    };
    constexpr int w = 800, h = 606;
    juce::Component window;
    Canvas canvas;
    window.setSize (w + 3, h + 44);
    window.addAndMakeVisible (canvas);
    canvas.setBounds (0, 44, w, h);

    // levels of every kind: hits over a sustained level, steep peaks, a quiet passage, anything at all, a pause that has just begun
    auto history = std::make_unique<st::LevelHistory>();
    history->setFrameRate (400.0);       // as the engine does
    st::HistoryReader reader (*history, 4096, 0.0f);
    juce::Random rng (7);
    auto push = [&] (int kind, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            float in = -120.0f, gr = 0.0f;
            const float hit = -2.0f - 0.12f * (float) (i % 170);
            if (kind == 0) { in = juce::jmax (hit, -14.0f + 2.0f * rng.nextFloat()); gr = juce::jmin (0.0f, -9.0f + 0.2f * (float) (i % 170)); }
            else if (kind == 1) { in = i % 31 < 2 ? -20.0f * rng.nextFloat() : -90.0f; gr = i % 31 < 2 ? -18.0f * rng.nextFloat() : 0.0f; }
            else if (kind == 2) { in = -41.0f + 6.0f * rng.nextFloat(); }
            else if (kind == 3) { in = -60.0f * rng.nextFloat(); gr = -24.0f * rng.nextFloat(); }
            history->push ({ in, in + gr, gr, in });
            if (i % 100 == 99) reader.update();
        }
        reader.update();
    };

    WaveRaster raster;                   // the same two all the way: they must not be confused by what they drew before
    plain::PlainWaveRaster reference;
    double position = 0.0;
    WaveRaster::Layout l;
    l.area = { 0.0f, 0.0f, 757.6f, (float) h };
    l.zeroY = 45.6f;
    l.pxPerDb = 10.4f;
    l.floorY = l.fadeTo = (float) h - 0.4f;
    l.fadeFrom = l.fadeTo - 195.0f;

    int worst = 0, pictures = 0;
    juce::int64 off = 0, values = 0;
    auto compare = [&] (float scale, bool soft)
    {
        auto picture = [&] (bool plainly)
        {
            const double fpp = juce::jmax (1.0, reader.getFrameRate()) / 190.0;
            canvas.draw = [&, plainly] (juce::Graphics& g, const juce::Component& c)
            {
                if (plainly) { reference.set (reader, position, fpp, l); if (soft) reference.drawSoft (g, c); else reference.draw (g, c); }
                else         { raster.set (reader, position, fpp, l);    if (soft) raster.drawSoft (g, c);    else raster.draw (g, c); }
            };
            juce::Image image (juce::Image::ARGB, juce::roundToInt (scale * (float) w), juce::roundToInt (scale * (float) (h + 44)), true);
            juce::Graphics g (image);
            g.fillAll (st::Theme::get().bg1);
            g.addTransform (juce::AffineTransform::translation (0.0f, 44.0f).scaled (scale));
            if (soft) g.reduceClipRegion (100, 430, 420, 140);
            canvas.paint (g);
            return image;
        };
        const auto a = picture (false), b = picture (true);
        const juce::Image::BitmapData x (a, juce::Image::BitmapData::readOnly), y (b, juce::Image::BitmapData::readOnly);
        int most = 0;
        for (int row = 0; row < x.height; ++row)
            for (int i = 0; i < 4 * x.width; ++i)
            {
                const int diff = std::abs ((int) x.getLinePointer (row)[i] - (int) y.getLinePointer (row)[i]);
                most = juce::jmax (most, diff);
                if (diff > 2) ++off;
            }
        worst = juce::jmax (worst, most);
        ++pictures;
        values += (juce::int64) x.height * x.width * 4;
        return most;
    };

    for (int kind : { 4, 0, 1, 2, 3, 4, 0 })
        for (int stretch = 0; stretch < 4; ++stretch)
        {
                push (kind, stretch == 0 ? 90 : stretch == 1 ? 500 : 1700);
            for (float threshold : { 0.0f, -6.0f, -14.0f, -24.0f, -36.0f })
            {
                l.thresholdY = l.zeroY - threshold * l.pxPerDb;
                l.area.setWidth (rng.nextInt (4) == 0 ? 600.0f + 157.6f * rng.nextFloat() : 757.6f);   // (the loudness readings slide open)
                position = (double) reader.end() - 3.0 - 5.0 * rng.nextDouble();
                const float scale = std::array { 1.0f, 1.2f, 1.5f, 2.0f }[(size_t) rng.nextInt (4)];
                for (bool soft : { false, true })
                {
                    const int most = compare (scale, soft);
                    check (most <= 6, juce::String (soft ? "the soft picture" : "the picture") + " is the plain one: kind " + juce::String (kind) + ", threshold "
                                          + juce::String (threshold, 1) + ", width " + juce::String (l.area.getWidth(), 1) + ", scale " + juce::String (scale, 1) + ": off by " + juce::String (most));
                }
            }
        }
    // (rounding: where several lines cross in one pixel)
    check (off * 20000 < values, juce::String (off) + " of " + juce::String (values) + " values are off by more than 2");
    std::cout << "  " << pictures << " pictures, at most " << worst << " of 255 off, " << off << " values by more than 2\n";
}

//==============================================================================
/** The window with music running through the plug-in, its frames advanced by hand. */
struct Window
{
    std::unique_ptr<StMasterProcessor> p = makeProcessor (48000.0, 400);
    std::unique_ptr<StMasterEditor> ed;
    const juce::AudioBuffer<float> song = music (48000.0, 4.0, 1.2f);
    int at = 0;
    bool silent = false;

    Window()
    {
        p->setGlobalLock (false);
        setParam (*p, ids::threshold, -9.0f);
        ed.reset (dynamic_cast<StMasterEditor*> (p->createEditor()));
        ed->driveFramesManually();
    }

    void step()
    {
        juce::AudioBuffer<float> block (2, 400);
        juce::MidiBuffer midi;
        for (int half = 0; half < 2; ++half)
        {
            block.clear();
            if (! silent)
                for (int c = 0; c < 2; ++c) block.copyFrom (c, 0, song, c, at, 400);
            at = (at + 400) % (song.getNumSamples() - 400);
            p->processBlock (block, midi);
        }
        ed->stepFrame (1.0 / 60.0);
    }

    void play (double seconds) { for (int i = 0; i < (int) (seconds * 60.0); ++i) step(); }

    juce::Image picture (float scale)
    {
        juce::Image image (juce::Image::ARGB, juce::roundToInt (scale * (float) ed->getWidth()), juce::roundToInt (scale * (float) ed->getHeight()), true);
        juce::Graphics g (image);
        g.addTransform (juce::AffineTransform::scale (scale));
        ed->paintEntireComponent (g, true);
        return image;
    }

    template <typename Kind>
    static Kind* find (juce::Component& c)
    {
        if (auto* it = dynamic_cast<Kind*> (&c)) return it;
        for (auto* child : c.getChildren())
            if (auto* it = find<Kind> (*child)) return it;
        return nullptr;
    }
};

/** What stands still in the window is kept as pictures (st::StillPicture, the grid, the popovers): after every kind of change
    they must show what drawing it anew shows. */
static void testStoredPictures()
{
    std::cout << "Stored pictures of the window\n";
    Window w;
    auto& ed = *w.ed;
    auto& p = *w.p;
    auto same = [&] (const juce::String& after)
    {
        // as in a window: a picture every other frame while things move, then it stands still
        for (int i = 0; i < 40; ++i)
        {
            w.step();
            if (i % 2 == 0 || i > 36) w.picture (2.0f);
        }
        st::pumpMessages (0.13);           // (the loudness is measured, and the header learns of a preset, by timers and messages)
        for (const float scale : { 2.0f, 1.5f })   // first the pictures kept above; then a scale where parts lie on half a pixel
        {
            for (int i = 0; i < 2; ++i) w.picture (scale);
            const auto kept = w.picture (scale);
            w.picture (1.7f);                   // another pixel scale: everything that was kept is dropped
            const auto anew = w.picture (scale);
            const juce::Image::BitmapData a (kept, juce::Image::BitmapData::readOnly), b (anew, juce::Image::BitmapData::readOnly);
            int most = 0, count = 0;
            juce::Point<int> where;
            for (int y = 0; y < a.height; ++y)
                for (int x = 0; x < a.width; ++x)
                    for (int c = 0; c < 4; ++c)
                    {
                        const int diff = std::abs ((int) a.getPixelPointer (x, y)[c] - (int) b.getPixelPointer (x, y)[c]);
                        if (diff > 4) ++count;
                        if (diff > most) { most = diff; where = { x, y }; }
                    }
            if (count > 0) st::testing::saveDifference (kept, anew, where, after);
            check (st::testing::onlyRounding (count, kept, anew), "kept pictures are up to date after: " + after + " (" + juce::String (count) + " values differ at scale " + juce::String (scale, 1)
                                   + ", at most by " + juce::String (most) + " at " + where.toString() + ")");
        }
        for (int i = 0; i < 2; ++i) w.picture (2.0f);   // kept again: the next change must not find an empty place
    };
    auto point = [] (juce::Component& c, juce::Point<float> at)
    {
        const auto e = st::testing::mouseEvent (c, at).withNewPosition (at);
        c.mouseEnter (e);
        c.mouseMove (e);
    };
    auto press = [] (juce::Component& c, juce::Point<float> at)
    {
        const auto e = st::testing::mouseEvent (c, at).withNewPosition (at);
        c.mouseDown (e);
        c.mouseUp (e);
    };

    auto& display = ed.getDisplay();
    auto& meters = ed.getMeterPanel();
    auto& dial = *ed.getTray().getKnob (ids::threshold);
    const juce::Point<float> nowhere (-100.0f, -100.0f);
    auto line = [&] { return juce::Point<float> (500.0f, display.dbToY (dial.getParameter().convertFrom0to1 (dial.getParameter().getValue()))); };

    w.play (4.0);                                                    same ("opening");
    setParam (p, ids::threshold, -14.0f);                            same ("a threshold");
    setParam (p, ids::threshold, 0.0f);                              same ("a threshold at the top");
    setParam (p, ids::threshold, -10.0f);
    point (display, line());                                         same ("pointing at the threshold");
    const auto start = line();
    display.mouseDown (st::testing::mouseEvent (display, start));
    display.mouseDrag (st::testing::mouseEvent (display, start.translated (0.0f, 30.0f)));
                                                                     same ("dragging the threshold");
    display.mouseUp (st::testing::mouseEvent (display, start.translated (0.0f, 30.0f)));
    display.mouseExit (st::testing::mouseEvent (display, nowhere));  same ("letting go of it");
    display.setHoverReadout (true);                                  same ("the readout with its Delta button");
    setParam (p, ids::delta, 1.0f);                                  same ("Delta");
    setParam (p, ids::delta, 0.0f);
    display.setHoverReadout (false);                                 same ("no Delta");
    display.mouseDoubleClick (st::testing::mouseEvent (display, line()));
                                                                     same ("typing a value in the display");
    if (auto* field = st::testing::openField (display)) { field->setText ("-7.5", false); if (field->onReturnKey) field->onReturnKey(); }
                                                                     same ("the value typed");
    point (dial, { 102.0f, 105.0f });                                same ("pointing at the dial");
    dial.showTextEntry();                                            same ("typing a value on the dial");
    if (auto* field = st::testing::openField (dial)) { field->setText ("-12", false); if (field->onReturnKey) field->onReturnKey(); }
                                                                     same ("the value typed on the dial");
    dial.mouseExit (st::testing::mouseEvent (dial, nowhere));
    setParam (p, ids::balance, 80.0f);                               same ("the balance");
    setParam (p, ids::inputGain, 9.0f);                              same ("more level, new held values");
    const auto box = meters.getPanelBox();
    for (int i = 0; i < 3; ++i) press (meters, { box.getX() + 41.6f + 44.8f * (float) i, box.getCentreY() });
                                                                     same ("the meters reset");
    setParam (p, ids::bypass, 1.0f);                                 same ("bypass, the output over 0 dB");
    setParam (p, ids::bypass, 0.0f);                                 same ("no bypass");
    point (meters, meters.getTab().getCentre());                     same ("pointing at the meters' tab");
    meters.setLoudnessOpen (true);
    for (int i = 0; i < 4; ++i) { w.step(); w.picture (2.0f); }      // (while it slides)
                                                                     same ("the loudness readings opening");
    point (meters, { meters.getPanelBox().getX() + 240.0f, meters.getPanelBox().getY() + 40.0f });
                                                                     same ("pointing at a reading");
    p.resetLoudness();                                               same ("the readings reset");
    w.play (11.0);
    ed.openPenalty();                                                same ("the loudness penalty");
    if (auto* popover = Window::find<PenaltyPopover> (ed))
    {
        point (*popover, { 120.0f, 100.0f });                        same ("pointing at a service");
        press (*popover, { 120.0f, 100.0f });                        same ("previewing a service");
        press (*popover, { 120.0f, 160.0f });                        same ("previewing another service");
        press (*popover, { 120.0f, 160.0f });                        same ("no preview");
        setParam (p, ids::output, -6.0f);
        w.play (3.0);                                                same ("another loudness in the open popover");
    }
    else check (false, "the penalty popover opens");
    ed.openDither();                                                 same ("the dither popover");
    setParam (p, ids::dither, 2.0f);                                 same ("another bit depth");
    press (display, { 500.0f, 300.0f });
    ed.mouseDown (st::testing::mouseEvent (display, { 500.0f, 300.0f }));
                                                                     same ("the popovers closed");
    meters.setLoudnessOpen (false);                                  same ("the loudness readings closed");
    p.presets.loadPreset (3);                                        same ("a preset");
    ed.setSize (StMasterEditor::designWidth * 3 / 4, StMasterEditor::designHeight * 3 / 4);
                                                                     same ("a smaller window");
    setParam (p, ids::threshold, -5.0f);                             same ("a threshold in the smaller window");
    ed.setSize (StMasterEditor::designWidth * 13 / 10, StMasterEditor::designHeight * 13 / 10);
                                                                     same ("a larger window");
    w.silent = true;                                                 same ("the music stopping");
    w.play (7.0);                                                    same ("silence");
    meters.setLoudnessOpen (true);                                   same ("the readings opened in silence");   // (they stand still: nothing hides a mistake)
    point (meters, { meters.getPanelBox().getX() + 240.0f, meters.getPanelBox().getY() + 40.0f });
                                                                     same ("pointing at a reading in silence");
    point (meters, meters.getTab().getCentre());                     same ("pointing at the tab in silence");
    meters.mouseExit (st::testing::mouseEvent (meters, nowhere));    same ("pointing at nothing in silence");
    w.silent = false;                                                same ("music again");
}

/** In silence nothing in the window may ask to be drawn once the history has run out. */
static void testRest()
{
    std::cout << "The window at rest\n";
    struct Count : juce::CachedComponentImage
    {
        int& paints;
        explicit Count (int& n) : paints (n) {}
        void paint (juce::Graphics&) override {}
        bool invalidateAll() override { ++paints; return true; }
        bool invalidate (const juce::Rectangle<int>&) override { ++paints; return true; }
        void releaseResources() override {}
    };
    for (const bool open : { false, true })
    {
        const juce::String with (open ? " (loudness and penalty open)" : "");
        int repaints = 0;
        Window w;
        if (open) { w.ed->getMeterPanel().setLoudnessOpen (true, false); w.ed->openPenalty(); }
        w.ed->setVisible (true);
        w.ed->setCachedComponentImage (new Count (repaints));   // told of every repaint of anything in it
        w.play (1.0);
        check (repaints > 50, "it moves while it plays: " + juce::String (repaints) + " repaints in a second" + with);
        w.silent = true;
        w.play (12.0);
        st::pumpMessages (0.5);
        repaints = 0;
        for (int i = 0; i < 6; ++i) { w.play (0.5); st::pumpMessages (0.1); }
        check (repaints == 0, "it rests in silence: " + juce::String (repaints) + " repaints in three seconds" + with);
        w.silent = false;
        w.play (0.5);
        check (repaints > 20, "it wakes up with the music: " + juce::String (repaints) + " repaints in half a second" + with);
    }
}

int runStateCompat (int& numChecks);   // StateCompat.cpp

/** All of them, or only those named after --only (Ceiling Delta ...): parts that can run side by side. */
static int runTests (const juce::StringArray& only)
{
    const std::pair<const char*, void (*)()> tests[] {
        { "Picture", testPicture },
        { "StoredPictures", testStoredPictures },
        { "Rest", testRest },
        { "Ceiling", testCeiling },
        { "TruePeak", testTruePeak },
        { "LatencyAndNulls", testLatencyAndNulls },
        { "Delta", testDelta },
        { "SampleRates", testSampleRates },
        { "UnityAndGain", testUnityAndGain },
        { "BalanceShape", testBalanceShape },
        { "Lookahead", testLookahead },
        { "LookaheadSteps", testLookaheadSteps },
        { "Links", testLinks },
        { "Dither", testDither },
        { "Loudness", testLoudness },
        { "Stress", testStress },
        { "Gestures", testGestures },
        { "Display", testDisplay },
        { "WheelAtRest", testWheelAtRest },
        { "TypedThreshold", testTypedThreshold },
        { "StateCompat", [] { int checks = 0; failures += runStateCompat (checks); } },
    };
    for (const auto& name : only)
        check (std::any_of (std::begin (tests), std::end (tests), [&] (const auto& t) { return name == t.first; }), "there is a test called " + name);
    for (const auto& t : tests)
        if (only.isEmpty() || only.contains (t.first))
        {
            const auto start = juce::Time::getMillisecondCounterHiRes();
            t.second();
            if (! only.isEmpty()) std::cout << "[" << t.first << ": " << juce::String ((juce::Time::getMillisecondCounterHiRes() - start) / 1000.0, 1) << " s]\n";
        }
    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILURES") << "\n";
    return failures == 0 ? 0 : 1;
}

int runSnapshots (int argc, char** argv);      // Snapshots.cpp
int runUseCaseVideos (int argc, char** argv);  // UseCases.cpp

int main (int argc, char** argv)
{
    juce::StringArray args (argv + 1, argc - 1);
    if (args.contains ("--load"))
    {
        // processor time while it plays, as a DAW's meter shows it (options: st_load.h)
        juce::ScopedJuceInitialiser_GUI gui;
        StMasterProcessor p;
        // (the states' set-ups all run, one after the other: only the last popover asked for opens)
        void (StMasterEditor::*wanted)() = nullptr;
        auto later = [&p, &wanted] (void (StMasterEditor::*open)())
        {
            wanted = open;
            juce::Timer::callAfterDelay (300, [&p, &wanted] { if (auto* ed = dynamic_cast<StMasterEditor*> (p.getActiveEditor())) (ed->*wanted)(); });
        };
        return st::runLoadTool (p, args, {
            { "loudness", [&p] { p.uiState.setProperty ("loudnessOpen", true, nullptr); } },
            { "busy", [&p] { p.setGlobalLock (false); setParam (p, ids::threshold, -14.0f); setParam (p, ids::inputGain, 6.0f); } },
            { "penalty", [later] { later (&StMasterEditor::openPenalty); } },
            { "dither", [later] { later (&StMasterEditor::openDither); } } });
    }
    if (args.contains ("--snapshot")) return runSnapshots (argc, argv);
    if (args.contains ("--usecases")) return runUseCaseVideos (argc, argv);
    juce::ScopedJuceInitialiser_GUI gui;
    if (args.contains ("--render")) return render (args);
    if (args.contains ("--picture")) { testPicture(); testStoredPictures(); testRest(); return failures == 0 ? 0 : 1; }
    if (args.contains ("--state-compat"))
    {
        int checks = 0;
        return runStateCompat (checks) == 0 ? 0 : 1;
    }
    juce::StringArray only;
    if (const int at = args.indexOf ("--only"); at >= 0)
        for (int i = at + 1; i < args.size(); ++i) only.add (args[i]);
    return runTests (only);
}
