// What fixtures/capture/capture.cpp (built with the released source) and StateCompat.cpp (the current code) both do: make the
// sessions and play the reference sound. Changing anything here makes the references in fixtures/ useless.
// Uses only what 0.1.0 already had.
#pragma once
#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace compat
{
using namespace stmaster;

//==============================================================================
// Sessions

inline void set (StMasterProcessor& p, const juce::String& id, float plain)
{
    auto& q = p.param (id);
    q.setValueNotifyingHost (q.convertTo0to1 (plain));
}
using Values = std::vector<std::pair<juce::String, float>>;
inline void set (StMasterProcessor& p, const Values& values) { for (auto& [id, v] : values) set (p, id, v); }

/** One step the user can undo. */
inline void edit (StMasterProcessor& p, const juce::String& id, float plain)
{
    p.undoManager.beginNewTransaction();
    set (p, id, plain);
    p.apvts.copyState();   // the undo manager hears of it now, not with the next timer
}

/** The window the way a user leaves it: its size and the loudness readings, set through the editor itself. */
inline void window (StMasterProcessor& p, float scale, bool loudnessOpen)
{
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    ed->setSize (juce::roundToInt ((float) StMasterEditor::designWidth * scale), juce::roundToInt ((float) StMasterEditor::designHeight * scale));
    if (auto* e = dynamic_cast<StMasterEditor*> (ed.get())) e->getMeterPanel().setLoudnessOpen (loudnessOpen, false);
}

inline int presetIndex (StMasterProcessor& p, const juce::String& name)
{
    const auto& list = p.presets.getPresets();
    for (size_t i = 0; i < list.size(); ++i) if (list[i].name == name) return (int) i;
    return -1;
}

struct Session
{
    juce::String name;
    std::function<void (StMasterProcessor&)> make;
    bool savesPreset = false;   // writes to the user's preset folder: only the capture tool makes it, in a spare home
};

/** Worth hearing, and nothing at its default but Delta, EXT, 1:1 and Bypass. */
inline Values audible()
{
    return { { ids::threshold, -9.37f }, { ids::balance, 63.4f }, { ids::smooth, 0.417f }, { ids::release, 0.231f }, { ids::transientLink, 22.5f },
             { ids::sustainLink, 71.3f }, { ids::linkLock, 0.0f }, { ids::inputGain, 2.35f }, { ids::output, -0.86f }, { ids::oversampling, 2.0f },
             { ids::truePeak, 1.0f }, { ids::dcFilter, 1.0f }, { ids::dither, 4.0f }, { ids::noiseShaping, 1.0f } };
}

inline const std::vector<Session>& sessions()
{
    static const std::vector<Session> all = []
    {
        std::vector<Session> v;
        auto add = [&v] (const juce::String& name, std::function<void (StMasterProcessor&)> f) { v.push_back ({ name, std::move (f) }); };
        auto values = [&add] (const juce::String& name, const Values& x) { add (name, [x] (StMasterProcessor& p) { set (p, x); }); };

        add ("default", [] (StMasterProcessor&) {});
        add ("dense", [] (StMasterProcessor& p)   // nothing at its default, the window's settings neither
        {
            set (p, { { ids::threshold, -13.37f }, { ids::balance, 23.4f }, { ids::smooth, 1.234f }, { ids::release, 0.277f }, { ids::transientLink, 37.5f },
                      { ids::sustainLink, 81.2f }, { ids::linkLock, 0.0f }, { ids::inputGain, 5.25f }, { ids::output, -4.56f }, { ids::unityGain, 1.0f },
                      { ids::delta, 1.0f }, { ids::oversampling, 3.0f }, { ids::truePeak, 1.0f }, { ids::dcFilter, 1.0f }, { ids::dither, 3.0f },
                      { ids::noiseShaping, 2.0f }, { ids::external, 1.0f }, { ids::bypass, 1.0f } });
            p.setGlobalLock (false);
            window (p, 1.25f, true);
        });
        values ("dense_audible", audible());

        // every parameter at the same point of its range: 0 and 100 are the extremes
        for (int percent : { 0, 10, 25, 50, 75, 90, 100 })
            add ("sweep" + juce::String (percent).paddedLeft ('0', 3), [percent] (StMasterProcessor& p)
            {
                for (auto* q : p.getParameters()) q->setValueNotifyingHost ((float) percent * 0.01f);
            });

        // Transients / Sustain: chained, loose, and chained with different values (automation can do that)
        values ("linked",         { { ids::threshold, -8.0f }, { ids::transientLink, 42.3f }, { ids::sustainLink, 42.3f }, { ids::linkLock, 1.0f } });
        values ("unlinked",       { { ids::threshold, -8.0f }, { ids::transientLink, 12.5f }, { ids::sustainLink, 88.8f }, { ids::linkLock, 0.0f } });
        values ("linked_unequal", { { ids::threshold, -8.0f }, { ids::transientLink, 20.0f }, { ids::sustainLink, 60.0f }, { ids::linkLock, 1.0f } });

        // from limiting to clipping
        values ("balance000", { { ids::threshold, -10.0f }, { ids::balance, 0.0f }, { ids::release, 0.4f }, { ids::smooth, 0.9f } });
        values ("balance050", { { ids::threshold, -10.0f }, { ids::balance, 50.0f }, { ids::release, 0.1f } });
        values ("balance100", { { ids::threshold, -10.0f }, { ids::balance, 100.0f }, { ids::smooth, 2.2f } });

        // the output stage
        for (int os = 0; os < limits::numOversampling; ++os)
            values ("oversampling" + juce::String (os), { { ids::threshold, -6.0f - (float) os }, { ids::balance, 80.0f - 10.0f * (float) os }, { ids::oversampling, (float) os },
                                                          { ids::truePeak, (float) (os & 1) }, { ids::output, -0.1f * (float) os } });
        for (int d = 0; d < 8; ++d)   // every bit depth, every shaping
            values ("dither" + juce::String (d), { { ids::threshold, -4.0f }, { ids::dither, (float) (d % 5 + 1) }, { ids::noiseShaping, (float) (d < 5 ? d % 4 : d - 4) }, { ids::output, -0.3f } });
        values ("unity",  { { ids::threshold, -7.5f }, { ids::unityGain, 1.0f }, { ids::output, -1.0f } });
        values ("delta",  { { ids::threshold, -7.5f }, { ids::delta, 1.0f }, { ids::oversampling, 1.0f } });
        values ("bypass", { { ids::threshold, -7.5f }, { ids::inputGain, -3.0f }, { ids::bypass, 1.0f }, { ids::oversampling, 2.0f } });
        values ("external", { { ids::threshold, -11.0f }, { ids::external, 1.0f }, { ids::balance, 35.0f }, { ids::sustainLink, 55.0f }, { ids::linkLock, 0.0f } });

        // presets: with Global Lock (keeps the levels and the output stage), without it, saved by the user
        add ("preset_locked", [] (StMasterProcessor& p)
        {
            set (p, { { ids::threshold, -6.66f }, { ids::output, -0.5f }, { ids::dither, 2.0f } });
            p.presets.loadPreset (presetIndex (p, "Open & Transparent"));
        });
        add ("preset_unlocked", [] (StMasterProcessor& p)
        {
            p.setGlobalLock (false);
            set (p, ids::threshold, -6.66f);
            p.presets.loadPreset (presetIndex (p, "CD 16-bit"));
        });
        add ("preset_edited", [] (StMasterProcessor& p)
        {
            p.presets.loadPreset (presetIndex (p, "Soft Clipper"));
            set (p, ids::smooth, 1.75f);
        });
        add ("preset_saved", [] (StMasterProcessor& p) { set (p, audible()); p.presets.saveUserPreset ("My Master"); });
        v.back().savesPreset = true;

        // A / B: only the active side is in a session, EXT belongs to both
        auto twoSides = [] (StMasterProcessor& p)
        {
            set (p, { { ids::threshold, -3.0f }, { ids::balance, 10.0f }, { ids::output, -1.0f }, { ids::external, 1.0f } });   // A
            p.ab.select (1);
            set (p, { { ids::threshold, -12.0f }, { ids::balance, 90.0f }, { ids::transientLink, 33.0f }, { ids::oversampling, 2.0f }, { ids::external, 0.0f } });   // B
        };
        add ("ab_on_b", twoSides);
        add ("ab_on_a", [twoSides] (StMasterProcessor& p) { twoSides (p); p.ab.select (0); });
        add ("ab_copied", [twoSides] (StMasterProcessor& p) { twoSides (p); p.ab.copyActiveToOther(); p.ab.toggle(); set (p, ids::smooth, 0.5f); });

        // undo and redo: the session holds where the user stopped
        add ("undone", [] (StMasterProcessor& p)
        {
            edit (p, ids::threshold, -5.0f);
            edit (p, ids::balance, 70.0f);
            edit (p, ids::threshold, -9.0f);
            edit (p, ids::truePeak, 1.0f);
            edit (p, ids::release, 0.33f);
            for (int i = 0; i < 3; ++i) p.undoManager.undo();
            p.undoManager.redo();
        });

        // the window
        add ("window_small", [] (StMasterProcessor& p) { set (p, ids::threshold, -4.2f); window (p, 0.75f, true); });
        add ("window_large", [] (StMasterProcessor& p) { set (p, ids::threshold, -4.2f); p.setGlobalLock (false); window (p, 1.5f, false); });
        add ("window_closed", [] (StMasterProcessor& p) { set (p, ids::threshold, -4.2f); window (p, 1.0f, true); window (p, 1.0f, false); p.setGlobalLock (false); p.setGlobalLock (true); });
        return v;
    }();
    return all;
}

//==============================================================================
// Sound

struct RenderSpec
{
    const char* name;
    const char* state;
    double rate;
    int block, channels;
    int sidechain;        // channels on the side-chain input, 0 = not connected
    bool silentKey;       // the side chain is connected, but silent (what a host gives an AU without a key)
    bool automation;      // parameters move while it plays
};

inline const std::vector<RenderSpec>& renderSpecs()
{
    static const std::vector<RenderSpec> specs = []
    {
        std::vector<RenderSpec> v
        {
            { "default",           "default",       48000.0, 512, 2, 0, false, false },
            { "dense",             "dense",         48000.0, 512, 2, 2, false, false },   // bypassed
            { "dense_audible",     "dense_audible", 48000.0, 512, 2, 0, false, false },
            { "dense_44k_333",     "dense_audible", 44100.0, 333, 2, 0, false, false },
            { "dense_96k_1024",    "dense_audible", 96000.0, 1024, 2, 0, false, false },
            { "dense_mono",        "dense_audible", 48000.0, 512, 1, 0, false, false },
            { "automation",        "dense_audible", 48000.0, 512, 2, 0, false, true },
            { "external",          "external",      48000.0, 512, 2, 2, false, false },
            { "external_mono_key", "external",      48000.0, 512, 2, 1, false, false },
            { "external_no_key",   "external",      48000.0, 512, 2, 0, false, false },   // EXT on, nothing connected
            { "external_silent",   "external",      48000.0, 512, 2, 2, true, false },
        };
        for (auto* s : { "linked", "unlinked", "balance000", "balance050", "balance100", "oversampling0", "oversampling1", "oversampling2", "oversampling3",
                         "oversampling4", "oversampling5", "oversampling6", "dither0", "dither1", "dither2", "dither3", "dither4", "dither5", "dither6", "dither7",
                         "unity", "delta", "bypass", "preset_locked", "preset_unlocked", "ab_on_b", "ab_on_a" })
            v.push_back ({ s, s, 48000.0, 512, 2, 0, false, false });
        return v;
    }();
    return specs;
}

constexpr int kRenderBlocks = 64;

/** The pieces kept as samples: the start of two loud blocks, a quiet one and the last one. */
constexpr int kKeptBlocks[] = { 6, 37, 45, 63 };
constexpr int kKeptSamples = 64;

/** Noise in bursts, 4 blocks loud (over full scale, so that the ceiling works even at the defaults), 4 quiet, left louder than
    right; the side chain has bursts of its own. */
inline void fillSignal (juce::AudioBuffer<float>& buf, juce::Random& r, int blockIndex, int mainChannels, bool silentKey)
{
    const float main = ((blockIndex / 4) & 1) != 0 ? 0.3f : 2.8f;
    const float key = silentKey ? 0.0f : blockIndex % 5 < 2 ? 1.8f : 0.03f;
    for (int i = 0; i < buf.getNumSamples(); ++i)
        for (int c = 0; c < buf.getNumChannels(); ++c)
        {
            const bool isKey = c >= mainChannels;
            const float level = isKey ? key : main * (c == 0 ? 1.0f : 0.6f);
            buf.setSample (c, i, level * (r.nextFloat() - 0.5f));
        }
}

/** Automation before block `b`: calls set (parameter ID, normalised value). Nothing here makes the plug-in re-prepare. */
template <typename Set>
void automate (int b, Set&& set)
{
    const float t = (float) b / (float) kRenderBlocks;
    set ("threshold", 0.4f + 0.5f * t);
    set ("balance", 1.0f - t);
    set ("output", 1.0f - 0.05f * (float) (b % 3));
    if (b % 5 == 0) set ("smooth", (float) (b / 5 % 4) / 3.0f);
    if (b % 6 == 3) set ("release", (float) (b / 6 % 3) / 2.0f);
    if (b % 7 == 2) { set ("transient_link", t); set ("sustain_link", 1.0f - t); }
    if (b % 10 == 4) set ("dither", (float) (b / 10 % 6) / 5.0f);
    if (b % 10 == 9) set ("noise_shaping", (float) (b / 10 % 4) / 3.0f);
    if (b == 12) set ("true_peak", 0.0f);
    if (b == 20) set ("true_peak", 1.0f);
    if (b == 24) set ("unity_gain", 1.0f);
    if (b == 32) set ("unity_gain", 0.0f);
    if (b == 36) set ("delta", 1.0f);
    if (b == 40) set ("delta", 0.0f);
    if (b == 46) set ("bypass", 1.0f);
    if (b == 50) set ("bypass", 0.0f);
    if (b == 54) set ("dc_filter", 0.0f);
    if (b == 58) set ("input_gain", 0.6f);
}

inline juce::uint32 fnv (const void* data, size_t size, juce::uint32 h = 2166136261u)
{
    const auto* bytes = static_cast<const juce::uint8*> (data);
    for (size_t i = 0; i < size; ++i) h = (h ^ bytes[i]) * 16777619u;
    return h;
}

struct Rendered
{
    std::vector<juce::uint32> hashes;   // one per block: FNV-1a of the raw floats, left then right
    std::vector<float> kept;            // kKeptSamples of each kept block, left then right
    float peak = 0.0f;

    void add (const juce::AudioBuffer<float>& b, int index, int channels)
    {
        juce::uint32 h = 2166136261u;
        for (int c = 0; c < channels; ++c)
        {
            h = fnv (b.getReadPointer (c), (size_t) b.getNumSamples() * sizeof (float), h);
            peak = juce::jmax (peak, b.getMagnitude (c, 0, b.getNumSamples()));
        }
        hashes.push_back (h);
        for (int k : kKeptBlocks)
            if (k == index)
                for (int c = 0; c < channels; ++c) kept.insert (kept.end(), b.getReadPointer (c), b.getReadPointer (c) + kKeptSamples);
    }
};

/** Plays the blocks. `process` gets a buffer with the main channels first, then the side chain. */
template <typename Process, typename Set>
Rendered play (const RenderSpec& spec, Process&& process, Set&& set)
{
    juce::AudioBuffer<float> buf (spec.channels + spec.sidechain, spec.block);
    juce::Random r (7);
    Rendered out;
    for (int b = 0; b < kRenderBlocks; ++b)
    {
        if (spec.automation) automate (b, set);
        fillSignal (buf, r, b, spec.channels, spec.silentKey);
        process (buf, b);
        out.add (buf, b, spec.channels);
    }
    return out;
}

/** Switches the channels on the way a host does, then prepares. False if the plug-in doesn't take them. */
inline bool prepare (StMasterProcessor& p, double rate = 48000.0, int block = 512, int channels = 2, int sidechain = 0)
{
    const auto channelSet = [] (int n) { return n == 0 ? juce::AudioChannelSet::disabled() : juce::AudioChannelSet::canonicalChannelSet (n); };
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (channelSet (channels));
    layout.inputBuses.add (channelSet (sidechain));
    layout.outputBuses.add (channelSet (channels));
    const bool ok = p.setBusesLayout (layout) && p.getTotalNumInputChannels() == channels + sidechain;
    p.setRateAndBufferSizeDetails (rate, block);
    p.prepareToPlay (rate, block);
    return ok;
}

/** Loads a session into a running, new instance, starts playback again and plays the reference signal.
    `pump` (seconds) runs the message loop. */
template <typename Pump>
Rendered render (const RenderSpec& spec, const juce::MemoryBlock& state, bool editorOpen, int& latency, Pump&& pump)
{
    StMasterProcessor p;
    juce::AudioBuffer<float> buf (spec.channels + spec.sidechain, spec.block);
    juce::MidiBuffer midi;
    auto silence = [&] (int blocks) { for (int i = 0; i < blocks; ++i) { buf.clear(); p.processBlock (buf, midi); } };
    prepare (p, spec.rate, spec.block, spec.channels, spec.sidechain);
    silence (2);
    p.setStateInformation (state.getData(), (int) state.getSize());
    silence (2);
    pump (0.03);
    silence (2);
    std::unique_ptr<juce::AudioProcessorEditor> ed (editorOpen ? p.createEditor() : nullptr);
    p.releaseResources();
    p.prepareToPlay (spec.rate, spec.block);
    auto out = play (spec, [&] (juce::AudioBuffer<float>& b, int index)
                     {
                         p.processBlock (b, midi);
                         if (editorOpen && index % 16 == 0) pump (0.005);
                     },
                     [&p] (const char* id, float v) { p.param (id).setValueNotifyingHost (v); });
    latency = p.getLatencySamples();
    return out;
}

/** The parameters of a saved state as the file has them (the whole <STATE>), to compare two saves to the last digit. */
inline juce::String stateXml (const juce::MemoryBlock& mb)
{
    const auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    auto* s = xml != nullptr ? xml->getChildByName ("STATE") : nullptr;
    return s != nullptr ? s->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()) : juce::String();
}

} // namespace compat
