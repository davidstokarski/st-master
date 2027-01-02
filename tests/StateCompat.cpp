// Sessions, presets and automation of released versions must come back unchanged: loads what 0.1.0 saved (tests/fixtures, see
// the README there) and compares every parameter, the window's settings, A / B, undo, the latency and the sound.
//   StMasterPluginTests --state-compat
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "StateFixtures.h"
#include <st_shell/testing/st_test_app.h>
#include "StateCompatShared.h"
#if JUCE_MAC
 #include <AudioToolbox/AudioToolbox.h>
 #include <dlfcn.h>
 #pragma clang diagnostic ignored "-Wnullable-to-nonnull-conversion"   // AudioToolbox C API in tests
#endif

int runStateCompat (int& numChecks);

using namespace stmaster;

namespace
{
// The references were made on an arm64 Mac. An optimised arm64 Mac build runs the same arithmetic, so there everything but
// the sound is compared exactly. Other CPUs round differently (libm, fused multiply-add, SIMD width).
#if JUCE_MAC && JUCE_ARM && ! JUCE_DEBUG && ! defined (STMASTER_COMPAT_TOLERANT)
constexpr bool sameArithmetic = true;
#else
constexpr bool sameArithmetic = false;
#endif

// A session loaded into a new instance: the same floats. Elsewhere log ranges may differ in the last bits: 1e-6 of the range is a
// few of those, far below any parameter's smallest step.
constexpr double kValueTolerance = sameArithmetic ? 0.0 : 1.0e-6;
// After a second trip (saved and loaded again, presets, A / B, undo): sessions hold plain values, and plain -> normalised -> plain
// can move the last bit or two (6e-8 each). The released version does the same; testOldBinary compares that bit for bit.
constexpr double kReloadTolerance = sameArithmetic ? 2.0e-7 : 1.0e-6;
// Sound: RMS of the difference relative to the RMS of the reference, over the kept samples. With dither a last
// bit can decide which way a sample gets rounded, and that is a whole step of 16 bit.
// The engine has become faster since the references were made and rounds differently, so this counts on every CPU.
constexpr double kSoundToleranceDb = -90.0, kDitheredToleranceDb = -60.0;

constexpr const char* kVersion = "0.1.0";

int checks = 0, failures = 0, comparisons = 0;
void check (bool ok, const juce::String& what)
{
    ++checks;
    if (! ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

/** Many comparisons of one kind as one check: reports how many failed and the first few. */
struct Tally
{
    juce::String what;
    int count = 0, bad = 0;
    juce::StringArray examples;
    double worst = 0.0;

    explicit Tally (const juce::String& w) : what (w) {}
    ~Tally()
    {
        comparisons += count;
        check (bad == 0 && count > 0, what + ": " + juce::String (bad) + " of " + juce::String (count) + " wrong. " + examples.joinIntoString ("; "));
    }
    void add (bool ok, const juce::String& example)
    {
        ++count;
        if (! ok) { ++bad; if (examples.size() < 6) examples.add (example); }
    }
    void isNear (double got, double expected, double tolerance, const juce::String& name)
    {
        const double d = std::abs (got - expected);
        worst = juce::jmax (worst, d);
        add (d <= tolerance, name + " = " + juce::String (got, 9) + ", was " + juce::String (expected, 9));
    }
};

//==============================================================================
/** A fixture file (embedded, so the tool runs anywhere); gzip files unpacked. */
juce::MemoryBlock embedded (const juce::String& fileName)
{
    juce::MemoryBlock mb;
    for (int i = 0; i < StateFixtures::namedResourceListSize; ++i)
        if (fileName == StateFixtures::originalFilenames[i])
        {
            int size = 0;
            const char* data = StateFixtures::getNamedResource (StateFixtures::namedResourceList[i], size);
            juce::MemoryInputStream in (data, (size_t) size, false);
            if (fileName.endsWith (".gz")) juce::GZIPDecompressorInputStream (&in, false, juce::GZIPDecompressorInputStream::gzipFormat).readIntoMemoryBlock (mb);
            else in.readIntoMemoryBlock (mb);
        }
    check (! mb.isEmpty(), "fixture " + fileName + " is there");
    return mb;
}

/** What the released version saved: "<session>.state" (getStateInformation, what hosts store) or "user.stpreset". */
const juce::MemoryBlock& saved (const juce::String& fileName)
{
    static std::map<juce::String, juce::MemoryBlock> files;
    if (files.empty())
    {
        const auto packed = embedded (juce::String ("sessions-") + kVersion + ".zip");
        juce::MemoryInputStream in (packed, false);
        juce::ZipFile zip (in);
        for (int i = 0; i < zip.getNumEntries(); ++i)
            if (const std::unique_ptr<juce::InputStream> s { zip.createStreamForEntry (i) }) s->readIntoMemoryBlock (files[zip.getEntry (i)->filename]);
    }
    check (files.count (fileName) == 1 && ! files[fileName].isEmpty(), "fixture " + fileName + " is there");
    return files[fileName];
}
const juce::MemoryBlock& session (const juce::String& state) { return saved (state + ".state"); }

juce::StringArray csvRow (const juce::String& line)
{
    juce::StringArray a;
    juce::String cell;
    bool quoted = false;
    for (auto t = line.getCharPointer(); ! t.isEmpty();)
    {
        const auto c = t.getAndAdvance();
        if (c == '"' && quoted && *t == '"') { cell << '"'; ++t; }
        else if (c == '"') quoted = ! quoted;
        else if (c == ',' && ! quoted) { a.add (cell); cell.clear(); }
        else cell << juce::String::charToString (c);
    }
    a.add (cell);
    return a;
}
std::vector<juce::StringArray> csvTable (const juce::String& file)
{
    auto lines = juce::StringArray::fromLines (embedded (file).toString());
    lines.removeEmptyStrings();
    std::vector<juce::StringArray> rows;
    for (auto& l : lines) rows.push_back (csvRow (l));
    if (rows.empty()) rows.emplace_back();
    return rows;
}
/** A float written with 9 digits, exactly. */
double number (const juce::String& s) { return (double) std::strtof (s.toRawUTF8(), nullptr); }

/** What the released plug-in told its host, and had after loading each session. */
struct Released
{
    struct Param
    {
        juce::String id, name, label, group, choices;
        juce::uint32 hostId = 0;
        double min = 0.0, max = 0.0, interval = 0.0, skew = 0.0, def = 0.0, defPlain = 0.0;
        int steps = 0, hint = 0;
        bool automatable = true;
        std::map<int, juce::String> text;            // percent of the range -> host text
        std::map<int, double> typed;                 // percent -> value when that text is typed in
    };
    struct State
    {
        int latency = 0;
        juce::String preset;
        juce::uint32 resaved = 0;                    // hash of the parameters when it is saved again
        std::map<juce::String, double> value, plain; // by parameter ID
    };
    struct Preset { juce::String name, category; std::map<juce::String, double> values; };   // plain values that aren't the default
    struct Render { int latency = 0; std::vector<juce::uint32> hashes; };                    // one hash per block

    std::vector<Param> params;                       // in host order
    std::map<juce::String, State> states;            // "<session>"; "<session>+editor" where an open window changes something
    std::vector<Preset> presets;
    std::map<juce::String, Render> renders;

    /** After loading with the window open. The chain is a part of the window: it makes Sustain follow if a session has it on
        with two different values. */
    const State& withEditor (const juce::String& s) const { const auto it = states.find (s + "+editor"); return it != states.end() ? it->second : states.at (s); }

    bool has (const juce::String& id) const { return std::any_of (params.begin(), params.end(), [&id] (auto& p) { return p.id == id; }); }
    /** What a saved state (compat::stateXml) has of the released parameters, as the file has it: later ones are left out. */
    juce::String only (const juce::String& stateXml) const
    {
        const auto xml = juce::parseXML (stateXml);
        if (xml == nullptr) return {};
        for (int i = xml->getNumChildElements(); --i >= 0;)
            if (auto* e = xml->getChildElement (i); ! has (e->getStringAttribute ("id"))) xml->removeChildElement (e, true);
        return xml->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader());
    }

    Released()
    {
        auto table = csvTable ("released-params.csv");
        for (size_t l = 1; l < table.size(); ++l)
        {
            const auto& c = table[l];
            const auto& head = table[0];
            check (c.size() == head.size() && c[0].getIntValue() == (int) l - 1, "row " + juce::String ((int) l) + " of the parameter table");
            if (c.size() != head.size()) continue;
            auto at = [&] (const juce::String& column) { return c[head.indexOf (column)]; };
            Param p;
            p.id = at ("id");
            p.name = at ("name");
            p.label = at ("label");
            p.group = at ("group");
            p.choices = at ("choices");
            p.hostId = (juce::uint32) at ("host_id").getLargeIntValue();
            p.min = number (at ("min"));
            p.max = number (at ("max"));
            p.interval = number (at ("interval"));
            p.skew = number (at ("skew"));
            p.def = number (at ("default"));
            p.defPlain = number (at ("default_plain"));
            p.steps = at ("steps").getIntValue();
            p.hint = at ("hint").getIntValue();
            p.automatable = at ("automatable") == "1";
            for (int i = 0; i < head.size(); ++i)
            {
                if (head[i].startsWith ("text_")) p.text[head[i].substring (5).getIntValue()] = c[i];
                if (head[i].startsWith ("typed_")) p.typed[head[i].substring (6).getIntValue()] = number (c[i]);
            }
            params.push_back (p);
        }
        table = csvTable ("released-values.csv");
        for (size_t l = 1; l < table.size(); ++l)
        {
            const auto& c = table[l];
            check (c.size() == table[0].size(), "row " + juce::String ((int) l) + " of the value table");
            auto& s = states[c[0]];
            s.latency = c[1].getIntValue();
            s.preset = c[2];
            s.resaved = (juce::uint32) c[3].getHexValue64();
            for (int i = 4; i < c.size(); ++i)
            {
                s.value[table[0][i]] = number (c[i].upToFirstOccurrenceOf ("|", false, false));
                s.plain[table[0][i]] = number (c[i].fromFirstOccurrenceOf ("|", false, false));
            }
        }
        table = csvTable ("released-presets.csv");
        for (size_t l = 1; l < table.size(); ++l)
        {
            const auto& c = table[l];
            if (c[0].getIntValue() == (int) presets.size()) presets.push_back ({ c[1], c[2], {} });
            if (c[3].isNotEmpty()) presets.back().values[c[3]] = number (c[4]);
        }
        table = csvTable ("released-renders.csv.gz");
        for (size_t l = 1; l < table.size(); ++l)
        {
            auto& r = renders[table[l][0]];
            r.latency = table[l][1].getIntValue();
            for (int i = 2; i < table[l].size(); ++i) r.hashes.push_back ((juce::uint32) table[l][i].getHexValue64());
        }
        check (params.size() == 18, "the released table has all 18 parameters");
        size_t plainStates = 0;
        for (auto& [name, s] : states) plainStates += name.endsWith ("+editor") ? 0 : 1;
        check (plainStates == compat::sessions().size(), "the released table has every session");
        check (renders.size() == compat::renderSpecs().size(), "all reference renders are there");
        check (presets.size() == 19, "the released table has 19 factory presets");
    }
};

juce::RangedAudioParameter* ranged (juce::AudioProcessorParameter* p) { return dynamic_cast<juce::RangedAudioParameter*> (p); }
int stepsOf (const juce::AudioProcessorParameter& p) { return p.isDiscrete() ? p.getNumSteps() : 0; }   // what hosts are told

/** Host-side ID of a parameter, as the JUCE VST3 and AU wrappers make it. */
juce::uint32 hostIdOf (const juce::String& paramId) { return (juce::uint32) paramId.hashCode() & 0x7fffffffu; }

void load (StMasterProcessor& p, const juce::MemoryBlock& mb) { p.setStateInformation (mb.getData(), (int) mb.getSize()); }

juce::MemoryBlock save (StMasterProcessor& p)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    return mb;
}
juce::uint32 hashOf (const juce::String& s) { return compat::fnv (s.toRawUTF8(), s.getNumBytesAsUTF8()); }

/** What is in a saved state. */
struct Saved
{
    std::map<juce::String, double> plain;                  // parameters
    std::map<juce::String, juce::String> ui;               // the window's settings
    juce::String presetName, presetIndex, version, stateXml;

    explicit Saved (const juce::MemoryBlock& mb) : stateXml (compat::stateXml (mb))
    {
        const auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        if (xml == nullptr) return;
        version = xml->getStringAttribute ("version");
        if (auto* s = xml->getChildByName ("STATE"))
        {
            presetName = s->getStringAttribute ("stPresetName");
            presetIndex = s->getStringAttribute ("stPresetIndex");
            for (auto* e : s->getChildWithTagNameIterator ("PARAM")) plain[e->getStringAttribute ("id")] = e->getDoubleAttribute ("value");
        }
        if (auto* u = xml->getChildByName ("UI"))
            for (int i = 0; i < u->getNumAttributes(); ++i) ui[u->getAttributeName (i)] = u->getAttributeValue (i);
    }
    bool flag (const juce::String& name, bool otherwise) const { const auto it = ui.find (name); return it != ui.end() ? it->second.getIntValue() != 0 : otherwise; }
    float scale() const { const auto it = ui.find ("scale"); return it != ui.end() ? it->second.getFloatValue() : 1.0f; }
};

/** Everything the old version saved about its window is still there (new versions may add to it). */
void expectUi (StMasterProcessor& p, const Saved& old, const juce::String& what)
{
    Tally t (what + ": window settings");
    t.add (p.isGlobalLock() == old.flag ("globalLock", true), "Global Lock is " + juce::String (p.isGlobalLock() ? "on" : "off"));
    for (auto& [name, value] : old.ui)
    {
        const auto now = p.uiState.getProperty (name).toString();
        // the window snaps to whole points; the rest are on / off
        const double tolerance = name == "scale" ? 1.0e-3 : 0.0;
        t.add (p.uiState.hasProperty (name) && std::abs (now.getDoubleValue() - value.getDoubleValue()) <= tolerance, name + " = " + now + ", was " + value);
    }
}

/** Plain values after a second trip: relative to the value, or to the range around 0. */
double plainTolerance (const Released::Param& r, double value, double tolerance)
{
    if (sameArithmetic && tolerance <= 0.0) return 0.0;
    return juce::jmax (tolerance, 2.0e-6) * juce::jmax (std::abs (value), r.min <= 0.0 ? r.max - r.min : 0.0);
}

/** Every parameter has the value the released version had: what the host and the knobs see, and what the sound engine gets.
    The ones it didn't have are at their default. */
void expectValues (StMasterProcessor& p, const Released& rel, const Released::State& state, const juce::String& what,
                   double tolerance = kReloadTolerance, const juce::StringArray& except = {})
{
    Tally t (what);
    for (auto& r : rel.params)
    {
        if (except.contains (r.id)) continue;
        if (auto* q = p.apvts.getParameter (r.id))
        {
            t.isNear (q->getValue(), state.value.at (r.id), tolerance, r.id);
            t.isNear (p.apvts.getRawParameterValue (r.id)->load(), state.plain.at (r.id), plainTolerance (r, state.plain.at (r.id), tolerance), r.id + " (plain)");
        }
        else t.add (false, r.id + " is gone");
    }
    for (auto* q : p.getParameters())
        if (const auto id = ranged (q)->paramID; ! rel.has (id)) t.isNear (q->getValue(), q->getDefaultValue(), 0.0, id + " (new)");
}

/** Opens the editor the way a host does (at the session's size), draws it, lets it run, draws it again. Nothing may change:
    not the saved parameters (to the last digit), not the window's settings, not the undo history. Then it closes again. */
void openEditor (StMasterProcessor& p, const juce::String& what)
{
    const Saved before (save (p));
    const bool undoBefore = p.undoManager.canUndo();
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        const float scale = before.scale();
        check (std::abs (ed->getWidth() - juce::roundToInt ((float) StMasterEditor::designWidth * scale)) <= 1
                   && std::abs (ed->getHeight() - juce::roundToInt ((float) StMasterEditor::designHeight * scale)) <= 1,
               what + ": the window opens at the session's size, now " + juce::String (ed->getWidth()) + " x " + juce::String (ed->getHeight()));
        juce::Image img (juce::Image::ARGB, juce::jlimit (1, 4000, ed->getWidth()), juce::jlimit (1, 4000, ed->getHeight()), true);
        for (int i = 0; i < 2; ++i)
        {
            { juce::Graphics g (img); ed->paintEntireComponent (g, true); }
            st::pumpMessages (0.02);
        }
        const bool open = before.flag ("loudnessOpen", false);
        auto* e = dynamic_cast<StMasterEditor*> (ed.get());
        check (e != nullptr && e->getMeterPanel().isLoudnessOpen() == open, what + ": the loudness readings are " + (open ? "open" : "closed") + " as in the session");
    }
    check (Saved (save (p)).stateXml == before.stateXml, what + ": opening the editor leaves the saved parameters as they are");
    expectUi (p, before, what + ", after the editor was open");
    check (p.undoManager.canUndo() == undoBefore, what + ": opening the editor adds nothing to undo");
}

//==============================================================================
/** What hosts key automation on: IDs, order, names, ranges, steps, defaults, texts. */
void testParameters (const Released& rel)
{
    std::cout << "  parameters\n";
    check (JucePlugin_ManufacturerCode == 0x53744175 && JucePlugin_PluginCode == 0x53746d73 && JucePlugin_IsSynth == 0,
           "plug-in identity ('Stms' 'StAu', an effect): hosts find the plug-in of an old session by it");
    check (juce::String (JucePlugin_Name) == "ST Master" && juce::String (JucePlugin_Manufacturer) == "Stokarski Studios", "plug-in and company name (also the preset folder)");

    StMasterProcessor p;
    check (p.getBusCount (true) == 2 && p.getBusCount (false) == 1 && p.getBus (true, 1)->getName() == "Sidechain" && ! p.getBus (true, 1)->isEnabledByDefault(),
           "a main input and output and a side chain that is off by default");
    const auto& params = p.getParameters();
    check (params.size() >= (int) rel.params.size(), "the 18 released parameters, now " + juce::String (params.size()));
    for (int i = (int) rel.params.size(); i < params.size(); ++i)   // the new ones come after them, in every host's order
        check (! rel.has (ranged (params[i])->paramID) && params[i]->getVersionHint() > 1, ranged (params[i])->paramID + " is a later parameter");
    Tally order ("same parameters at the same index"), names ("parameter names"), ranges ("ranges"), steps ("number of steps"), defaults ("defaults"),
          text ("text at fixed points of the range"), typed ("text typed in"), choices ("choices"), hostIds ("host IDs (VST3 / AU automation)"),
          labels ("units"), groups ("parameter groups"), flags ("automatable, version hint");
    for (size_t i = 0; i < rel.params.size(); ++i)
    {
        const auto& r = rel.params[i];
        auto* q = (int) i < params.size() ? ranged (params[(int) i]) : nullptr;
        order.add (q != nullptr && q->paramID == r.id, r.id + " -> " + (q != nullptr ? q->paramID : juce::String ("nothing")));
        q = p.apvts.getParameter (r.id);   // the rest by ID, so that one moved parameter isn't 200 errors
        hostIds.add (q != nullptr && hostIdOf (q->paramID) == r.hostId, r.id);
        if (q == nullptr) continue;
        names.add (q->getName (200) == r.name, r.id + " \"" + q->getName (200) + "\", was \"" + r.name + "\"");
        labels.add (q->getLabel() == r.label, r.id);
        const auto g = p.getParameterTree().getGroupsForParameter (q);
        groups.add ((g.isEmpty() ? juce::String() : g.getLast()->getID()) == r.group, r.id);
        flags.add (q->isAutomatable() == r.automatable && q->getVersionHint() == r.hint, r.id);
        const auto& range = q->getNormalisableRange();
        ranges.isNear (range.start, r.min, 0.0, r.id + " minimum");
        ranges.isNear (range.end, r.max, 0.0, r.id + " maximum");
        ranges.isNear (range.interval, r.interval, 0.0, r.id + " interval");
        ranges.isNear (range.skew, r.skew, 0.0, r.id + " skew");
        steps.add (stepsOf (*q) == r.steps, r.id + " has " + juce::String (stepsOf (*q)) + ", had " + juce::String (r.steps));
        defaults.isNear (q->getDefaultValue(), r.def, kValueTolerance, r.id);
        defaults.isNear (q->convertFrom0to1 (q->getDefaultValue()), r.defPlain, plainTolerance (r, r.defPlain, kValueTolerance), r.id + " (plain)");
        for (auto& [percent, t] : r.text)
        {
            text.add (q->getText ((float) percent * 0.01f, 200) == t, r.id + " at " + juce::String (percent) + "%: " + q->getText ((float) percent * 0.01f, 200) + ", was " + t);
            typed.isNear (q->getValueForText (t), r.typed.at (percent), kValueTolerance, r.id + " \"" + t + "\"");
        }
        if (r.steps > 0)
        {
            juce::StringArray c;
            for (int k = 0; k < stepsOf (*q); ++k) c.add (q->getText ((float) k / (float) juce::jmax (1, stepsOf (*q) - 1), 200));
            choices.add (c.joinIntoString ("|") == r.choices, r.id + ": " + c.joinIntoString ("|"));
        }
    }
}

/** Every saved session, the way hosts restore it: into a running instance, before playback is set up, with the window open. */
void testStates (const Released& rel)
{
    std::cout << "  sessions\n";
    for (auto& s : compat::sessions())
    {
        const auto& name = s.name;
        const auto& blob = session (name);
        const auto& was = rel.states.at (name);
        const Saved old (blob);
        check (old.version == kVersion && old.plain.size() == rel.params.size(), name + " is a session of " + kVersion);

        StMasterProcessor p;
        check (compat::prepare (p), name + ": stereo");
        load (p, blob);
        expectValues (p, rel, was, name + " loads with the old values", kValueTolerance);
        expectUi (p, old, name);
        st::pumpMessages (0.02);   // stateRestored, the oversampling and latency change
        check (p.getLatencySamples() == was.latency, name + " latency " + juce::String (p.getLatencySamples()) + ", was " + juce::String (was.latency));
        check (p.presets.getCurrentName() == was.preset, name + " shows the preset name " + was.preset);
        check (! p.undoManager.canUndo() && p.ab.getActive() == 0, name + ": nothing to undo, side A, as after loading in " + kVersion);

        // opening the editor must not touch any of it
        openEditor (p, name);
        expectValues (p, rel, was, name + " unchanged after the editor was open", kValueTolerance);
        check (p.getLatencySamples() == was.latency, name + " latency after the editor was open");

        // save -> load -> save
        const auto again = save (p);
        const Saved a (again);
        if (sameArithmetic) check (hashOf (rel.only (a.stateXml)) == was.resaved, name + " saved again is what " + kVersion + " saves, to the last digit");
        check ((int) a.plain.size() == p.getParameters().size(), name + " saves every parameter");
        check (a.presetName == old.presetName && a.presetIndex == old.presetIndex, name + " keeps its preset");
        {
            StMasterProcessor q;
            load (q, again);   // before prepareToPlay this time
            compat::prepare (q);
            st::pumpMessages (0.01);
            expectValues (q, rel, was, name + " after another save and load");
            expectUi (q, old, name + " after another save and load");
            check (q.getLatencySamples() == was.latency, name + " latency when loaded before playback");
        }

        // into an instance whose window is open
        {
            StMasterProcessor q;
            compat::prepare (q);
            {
                std::unique_ptr<juce::AudioProcessorEditor> ed (q.createEditor());
                st::pumpMessages (0.01);
                load (q, blob);
                st::pumpMessages (0.05);
                const auto& open = rel.withEditor (name);
                expectValues (q, rel, open, name + " loaded with the window open", kValueTolerance);
                if (sameArithmetic) check (hashOf (rel.only (compat::stateXml (save (q)))) == open.resaved, name + " loaded with the window open saves what " + kVersion + " saves");
                check (q.getLatencySamples() == open.latency, name + " latency when loaded with the window open");
            }
        }
    }

    // one instance, one session after another: nothing of the previous one stays
    {
        StMasterProcessor p;
        compat::prepare (p);
        for (auto* s : { "dense", "default", "sweep100", "external", "dense_audible", "default", "oversampling6", "preset_unlocked" })
        {
            load (p, session (s));
            st::pumpMessages (0.02);
            expectValues (p, rel, rel.states.at (s), juce::String (s) + " loaded over another session");
            check (p.getLatencySamples() == rel.states.at (s).latency, juce::String (s) + " loaded over another session: latency");
        }
    }

    // the fixtures have what they stand for
    for (auto& r : rel.params)
        check (std::abs (rel.states.at ("dense").value.at (r.id) - r.def) > 1.0e-3, "the dense session has " + r.id + " away from its default");
    const Saved dense (session ("dense"));
    check (! dense.flag ("globalLock", true) && dense.flag ("loudnessOpen", false) && std::abs (dense.scale() - 1.25f) < 0.001f, "the dense session has Global Lock off, the loudness readings open and a larger window");
    check (rel.states.at ("ab_on_a").value.at ("balance") < 0.2 && rel.states.at ("ab_on_b").value.at ("balance") > 0.8, "sides A and B are different sessions");
}

/** The same work done in this build ends in the same session: presets, Global Lock, A / B, undo, the window. */
void testSameWork (const Released& rel)
{
    std::cout << "  the same work\n";
    for (auto& s : compat::sessions())
    {
        if (s.savesPreset) continue;   // would write to the user's preset folder
        StMasterProcessor p;
        compat::prepare (p);
        s.make (p);
        st::pumpMessages (0.01);
        const Saved old (session (s.name)), now (save (p));
        if (sameArithmetic) check (rel.only (now.stateXml) == rel.only (old.stateXml), s.name + " made again saves the same parameters:\n    " + now.stateXml + "\n  was\n    " + old.stateXml);
        else
        {
            Tally t (s.name + " made again");
            for (auto& [id, v] : old.plain)
            {
                const auto it = now.plain.find (id);
                t.add (it != now.plain.end() && std::abs (it->second - v) <= 1.0e-4, id);
            }
        }
        expectUi (p, old, s.name + " made again");
    }
}

/** A / B and undo, started from an old session. */
void testAbAndUndo (const Released& rel)
{
    std::cout << "  A / B and undo\n";
    const auto& was = rel.states.at ("dense_audible");
    const juce::StringArray ext { ids::external };
    for (const bool editor : { false, true })
    {
        const juce::String with (editor ? " (window open)" : "");
        StMasterProcessor p;
        compat::prepare (p);
        std::unique_ptr<juce::AudioProcessorEditor> ed (editor ? p.createEditor() : nullptr);
        load (p, session ("dense_audible"));
        st::pumpMessages (0.03);
        p.ab.select (1);
        st::pumpMessages (0.01);
        expectValues (p, rel, was, "side B starts as a copy of A" + with);
        compat::set (p, { { ids::threshold, -20.0f }, { ids::balance, 5.0f }, { ids::transientLink, 99.0f }, { ids::dither, 0.0f }, { ids::oversampling, 0.0f }, { ids::external, 1.0f } });
        st::pumpMessages (0.01);
        p.ab.select (0);
        st::pumpMessages (0.03);
        expectValues (p, rel, was, "side A comes back" + with, kReloadTolerance, ext);
        check (p.param (ids::external).getValue() > 0.5f, "EXT belongs to both sides" + with);
        check (p.getLatencySamples() == was.latency, "side A comes back: latency" + with);
        p.ab.toggle();
        st::pumpMessages (0.01);
        check (std::abs (p.getThresholdDb() + 20.0f) < 0.001f && std::abs (p.apvts.getRawParameterValue (ids::balance)->load() - 5.0f) < 0.001f, "and side B" + with);
        p.ab.toggle();
        compat::set (p, ids::external, 0.0f);
        p.apvts.copyState();
        p.undoManager.clearUndoHistory();

        // four edits (Transients and Sustain aren't chained in this session), all undone
        compat::edit (p, ids::threshold, -1.0f);
        compat::edit (p, ids::smooth, 2.5f);
        compat::edit (p, ids::truePeak, 0.0f);
        compat::edit (p, ids::sustainLink, 5.0f);
        st::pumpMessages (0.01);
        int undone = 0;
        for (; p.undoManager.canUndo() && undone < 20; ++undone) p.undoManager.undo();
        st::pumpMessages (0.01);
        check (undone == 4, "four edits are four steps of undo" + with + ", now " + juce::String (undone));
        expectValues (p, rel, was, "undo leads back to the session" + with);
        for (int i = 0; i < 4; ++i) p.undoManager.redo();
        check (std::abs (p.getThresholdDb() + 1.0f) < 0.001f && p.param (ids::truePeak).getValue() < 0.5f, "and redo forward again" + with);
    }
}

/** The preset of a session, a user preset saved by the old version, factory presets. */
void testPresets (const Released& rel)
{
    std::cout << "  presets\n";
    for (auto* s : { "preset_locked", "preset_unlocked", "preset_edited" })
    {
        StMasterProcessor p;
        load (p, session (s));
        st::pumpMessages (0.02);
        const int i = p.presets.getCurrentIndex();
        check (juce::isPositiveAndBelow (i, (int) p.presets.getPresets().size()) && p.presets.getPresets()[(size_t) i].name == rel.states.at (s).preset,
               juce::String (s) + " finds its factory preset again");
    }

    // a user preset, loaded over another session: Global Lock decides what it changes
    const auto session_ = getSessionParameters();    // EXT; Delta and Bypass since 2027 (before, a preset switched them off without the lock)
    for (auto* before : { "dense", "window_small" })   // Global Lock off, on
    {
        const auto what = juce::String ("user preset over ") + before;
        juce::TemporaryFile temp (".stpreset");
        const auto& preset = saved ("user.stpreset");
        temp.getFile().replaceWithData (preset.getData(), preset.getSize());
        StMasterProcessor q;
        load (q, session (before));
        st::pumpMessages (0.01);
        check (q.presets.loadPresetFile (temp.getFile()), what + " loads");
        auto kept = session_;
        if (q.isGlobalLock()) kept.addArray (getGlobalLockParameters());
        auto changed = session_;
        for (auto& r : rel.params) if (! kept.contains (r.id)) changed.add (r.id);
        expectValues (q, rel, rel.states.at ("preset_saved"), what + " has the old values", kReloadTolerance, kept);
        if (q.isGlobalLock()) expectValues (q, rel, rel.states.at (before), what + " keeps the levels and the output stage", kReloadTolerance, changed);
        else for (auto& id : session_) check (std::abs (q.param (id).getValue() - rel.states.at (before).value.at (id)) < 1.0e-6, what + " keeps " + id);
        expectUi (q, Saved (session (before)), what + " leaves the window alone");
        check (q.presets.getCurrentName() == "My Master", what + " name");
        st::pumpMessages (0.01);
    }

    // factory presets: same place, same name, same values
    StMasterProcessor p;
    const auto list = p.presets.getPresets();
    check (list.size() >= rel.presets.size(), "no factory preset is missing");
    for (size_t i = 0; i < rel.presets.size(); ++i)
    {
        const auto& old = rel.presets[i];
        load (p, session ("dense"));   // Global Lock off
        st::pumpMessages (0.005);
        const bool there = i < list.size() && list[i].isFactory && list[i].name == old.name && list[i].category == old.category;
        check (there, "factory preset " + juce::String ((int) i) + " is " + old.name + " in " + old.category);
        if (! there || ! p.presets.loadPreset ((int) i)) continue;
        Tally t ("factory preset " + old.name);
        for (auto& r : rel.params)
        {
            if (session_.contains (r.id)) continue;
            const auto it = old.values.find (r.id);
            const double v = it == old.values.end() ? r.defPlain : it->second;
            t.isNear (p.apvts.getRawParameterValue (r.id)->load(), v, plainTolerance (r, v, kReloadTolerance), r.id);
        }
    }
}

/** User presets of the old version turn up in the list. Writes to the home folder, so it only runs in a spare one:
    CFFIXED_USER_HOME=<empty folder>. */
void testPresetFolder (const Released& rel)
{
   #if JUCE_MAC
    const auto presetRoot = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Audio/Presets");
    if (juce::SystemStats::getEnvironmentVariable ("CFFIXED_USER_HOME", {}).isEmpty() || presetRoot.exists())
    {
        std::cout << "  preset folder: skipped (set CFFIXED_USER_HOME to an empty folder)\n";
        return;
    }
    std::cout << "  preset folder\n";
    const auto& preset = saved ("user.stpreset");
    const auto folder = presetRoot.getChildFile ("Stokarski Studios/ST Master");   // where 0.1.0 saved it
    folder.createDirectory();
    folder.getChildFile ("My Master.stpreset").replaceWithData (preset.getData(), preset.getSize());
    {
        StMasterProcessor p;
        load (p, session ("preset_saved"));   // refers to that preset
        st::pumpMessages (0.02);
        const int i = p.presets.getCurrentIndex();
        const bool found = juce::isPositiveAndBelow (i, (int) p.presets.getPresets().size()) && p.presets.getPresets()[(size_t) i].name == "My Master";
        check (found, "a session finds its user preset in the old version's folder");
        load (p, session ("dense"));   // Global Lock off
        st::pumpMessages (0.02);
        check (found && p.presets.loadPreset (i), "it loads from the list");
        expectValues (p, rel, rel.states.at ("preset_saved"), "user preset from the old version's folder", kReloadTolerance, getSessionParameters());
    }
    presetRoot.deleteRecursively();   // the one made above, in the spare home
   #else
    juce::ignoreUnused (rel);
   #endif
}

/** Missing, unknown and broken parts of a state. */
void testOddStates (const Released& rel)
{
    std::cout << "  incomplete and odd states\n";
    const auto& was = rel.states.at ("dense");
    const auto& source = session ("dense");
    auto edited = [&source] (const std::function<void (juce::XmlElement&)>& edit)
    {
        auto xml = juce::AudioProcessor::getXmlFromBinary (source.getData(), (int) source.getSize());
        if (xml != nullptr) edit (*xml);
        juce::MemoryBlock mb;
        if (xml != nullptr) juce::AudioProcessor::copyXmlToBinary (*xml, mb);
        return mb;
    };
    auto expectIntact = [&] (const juce::String& what, const juce::MemoryBlock& blob)
    {
        StMasterProcessor p;
        load (p, blob);
        st::pumpMessages (0.01);
        openEditor (p, what);
        expectValues (p, rel, was, what, kValueTolerance);
    };

    expectIntact ("no UI state", edited ([] (juce::XmlElement& x) { x.deleteAllChildElementsWithTagName ("UI"); }));
    expectIntact ("empty UI state", edited ([] (juce::XmlElement& x) { x.getChildByName ("UI")->removeAllAttributes(); }));
    expectIntact ("no version", edited ([] (juce::XmlElement& x) { x.removeAttribute ("version"); }));
    expectIntact ("unknown UI properties, children and parameters", edited ([] (juce::XmlElement& x)
    {
        auto* ui = x.getChildByName ("UI");
        ui->setAttribute ("fromTheFuture", "yes");
        ui->createNewChildElement ("Panel")->setAttribute ("open", 1);
        auto* p = x.getChildByName ("STATE")->createNewChildElement ("PARAM");
        p->setAttribute ("id", "unknown");
        p->setAttribute ("value", 0.5);
        x.getChildByName ("STATE")->createNewChildElement ("SOMETHING");
        x.createNewChildElement ("ELSE");
    }));
    {
        auto longer = source;   // VST3 hosts store a few more bytes of JUCE's own after ours
        longer.append ("JUCEPrivateData and more", 24);
        expectIntact ("more data after the state", longer);
    }
    // every combination of the window's settings
    for (auto* lock : { "0", "1" })
        for (auto* readings : { "0", "1" })
            for (auto* scale : { "0.75", "1.0", "1.5" })
            {
                const auto what = juce::String ("window: lock ") + lock + ", readings " + readings + ", size " + scale;
                const auto blob = edited ([&] (juce::XmlElement& x)
                {
                    auto* ui = x.getChildByName ("UI");
                    ui->setAttribute ("globalLock", lock);
                    ui->setAttribute ("loudnessOpen", readings);
                    ui->setAttribute ("scale", scale);
                });
                StMasterProcessor p;
                load (p, blob);
                openEditor (p, what);
                expectUi (p, Saved (blob), what);
            }

    // a parameter the state doesn't have is at its default
    {
        const juce::StringArray missing { ids::threshold, ids::smooth, ids::linkLock, ids::oversampling };
        StMasterProcessor p;
        load (p, edited ([&] (juce::XmlElement& x)
        {
            auto* s = x.getChildByName ("STATE");
            for (auto& id : missing) s->removeChildElement (s->getChildByAttribute ("id", id), true);
        }));
        expectValues (p, rel, was, "state with missing parameters: the others", kValueTolerance, missing);
        Tally t ("missing parameters are at their default in a new instance");
        for (auto& id : missing) t.isNear (p.param (id).getValue(), p.param (id).getDefaultValue(), kReloadTolerance, id);
    }

    // garbage changes nothing
    {
        StMasterProcessor p;
        load (p, source);
        juce::MemoryBlock half (source.getData(), source.getSize() / 2), zeros (256, true);
        load (p, half);
        load (p, zeros);
        load (p, {});
        expectValues (p, rel, was, "a broken state leaves the instance as it was", kValueTolerance);
    }
    st::pumpMessages (0.02);
}

//==============================================================================
float raw (StMasterProcessor& p, const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }
/** What the engine multiplies its output by after the dynamics. */
float makeUp (StMasterProcessor& p) { return juce::Decibels::decibelsToGain (raw (p, ids::output) - (raw (p, ids::unityGain) > 0.5f ? 0.0f : raw (p, ids::threshold))); }

/** What a released version would have played, by this build's samples: it put the make-up and Out on Delta too, and played that as loud
    as 20 dB over its level in the input. Everything else in the sound is unchanged, so their gain on the part that is Delta is all
    that has to be added. */
std::vector<float> withOldMakeUp (const compat::RenderSpec& spec, const juce::MemoryBlock& state, const compat::Rendered& now)
{
    StMasterProcessor p;
    load (p, state);
    if (raw (p, ids::bypass) > 0.5f || (raw (p, ids::delta) < 0.5f && ! spec.automation)) return now.kept;

    st::dsp::LinearSmoother gain, share;
    for (auto [s, v] : { std::pair { &gain, makeUp (p) }, std::pair { &share, raw (p, ids::delta) } })
    {
        s->prepare (spec.rate, 20.0);
        s->setCurrentAndTarget (v);
    }
    compat::set (p, ids::delta, 1.0f);        // Delta alone: until the automation has switched it off again, which is after the block that counts
    int latency = 0;
    const auto delta = compat::render (spec, save (p), false, latency, st::pumpMessages);
    compat::set (p, ids::delta, share.getTarget());

    dsp::CeilingGuard guard;
    guard.prepare (spec.rate, spec.channels);
    std::vector<float> gains ((size_t) guard.getLatency(), gain.getCurrent()), old (now.kept);      // the guard comes after the gain
    for (int b = 0, k = 0; b < compat::kRenderBlocks; ++b)
    {
        if (spec.automation) compat::automate (b, [&p] (const char* id, float v) { p.param (id).setValueNotifyingHost (v); });
        gain.setTarget (makeUp (p));
        share.setTarget (raw (p, ids::delta));
        const bool kept = std::find (std::begin (compat::kKeptBlocks), std::end (compat::kKeptBlocks), b) != std::end (compat::kKeptBlocks);
        for (int i = 0; i < spec.block; ++i)
        {
            const float on = share.getNext(), g = gains[gains.size() - (size_t) guard.getLatency()];
            gains.push_back (gain.getNext());
            if (kept && i < compat::kKeptSamples)
                for (int c = 0; c < spec.channels; ++c)
                {
                    const auto at = (size_t) ((k * spec.channels + c) * compat::kKeptSamples + i);
                    old[at] += on * (g - 1.0f) * delta.kept[at];
                    if (raw (p, ids::dither) > 0.0f) old[at] = juce::jlimit (-1.0f, 1.0f, old[at]);     // the dither cut Delta off there
                }
        }
        k += kept ? 1 : 0;
    }
    return old;
}

/** The same samples come out as from the released version, with its make-up on Delta: every block on the same CPU type, else the kept pieces closely. */
void testSound (const Released& rel)
{
    std::cout << "  sound (with a tolerance)\n";
    const auto samples = embedded ("released-renders.f32.gz");
    size_t offset = 0;
    int identical = 0, blocks = 0;
    for (auto& spec : compat::renderSpecs())
    {
        const auto it = rel.renders.find (spec.name);
        const auto length = (size_t) (spec.channels * compat::kKeptSamples) * std::size (compat::kKeptBlocks);
        const auto* old = static_cast<const float*> (samples.getData()) + offset;
        offset += length;
        const bool enough = offset * sizeof (float) <= samples.getSize() && it != rel.renders.end();
        check (enough, juce::String (spec.name) + ": samples of the reference");
        if (! enough) continue;

        for (const bool editorOpen : { false, true })   // an open window must not change the sound either
        {
            const auto what = juce::String (spec.name) + (editorOpen ? " (window open)" : "");
            int latency = 0;
            const auto now = compat::render (spec, session (spec.state), editorOpen, latency, st::pumpMessages);
            check (latency == it->second.latency, what + " latency " + juce::String (latency) + ", was " + juce::String (it->second.latency));
            const bool sameLength = now.kept.size() == length && now.hashes.size() == it->second.hashes.size();
            check (sameLength, what + ": length of the reference");
            if (! sameLength) continue;

            double sum = 0.0, diff = 0.0;
            const auto kept = withOldMakeUp (spec, session (spec.state), now);
            for (size_t i = 0; i < length; ++i)
            {
                sum += (double) old[i] * old[i];
                diff += ((double) kept[i] - old[i]) * ((double) kept[i] - old[i]);
            }
            check (sum > 0.0, what + ": the reference isn't silent");
            const double db = diff > 0.0 ? 10.0 * std::log10 (diff / juce::jmax (1.0e-20, sum)) : -999.0;
            int same = 0, first = -1;
            for (int b = 0; b < compat::kRenderBlocks; ++b)
            {
                if (now.hashes[(size_t) b] == it->second.hashes[(size_t) b]) ++same;
                else if (first < 0) first = b;
            }
            identical += same;
            blocks += compat::kRenderBlocks;
            const auto result = juce::String (same) + " of " + juce::String (compat::kRenderBlocks) + " blocks identical"
                                + (first >= 0 ? ", first difference in block " + juce::String (first) + ", kept samples " + juce::String (db, 1) + " dB off" : juce::String());
            std::cout << "    " << what << ": " << result << "\n";
            const bool dithered = spec.automation || rel.states.at (spec.state).value.at (ids::dither) > 0.0;
            check (db < (dithered ? kDitheredToleranceDb : kSoundToleranceDb), what + " sounds as before: " + result);
        }
    }
    comparisons += blocks;
    check (offset * sizeof (float) == samples.getSize(), "no reference samples left over");
    std::cout << "    " << identical << " of " << blocks << " blocks identical\n";
}

//==============================================================================
#if JUCE_MAC
/** A released AU, loaded from its bundle (not the installed one). */
struct OldAu
{
    AudioUnit unit = nullptr;
    juce::AudioBuffer<float> in { 2, 512 }, out { 2, 512 };
    Float64 time = 0;

    explicit OldAu (const juce::File& component)
    {
        auto* lib = dlopen (component.getChildFile ("Contents/MacOS/ST Master").getFullPathName().toRawUTF8(), RTLD_NOW | RTLD_LOCAL);
        if (lib == nullptr) return;
        const auto factory = (AudioComponentFactoryFunction) dlsym (lib, "ST_MasterAUFactory");
        if (factory == nullptr) return;
        const AudioComponentDescription d { kAudioUnitType_Effect, 'Stms', 'StAu', 0, 0 };
        static UInt32 version = 1;   // one registration (in this process only) per name and version
        CFStringRef name = ("Released: ST Master " + juce::String (version)).toCFString();
        const auto c = AudioComponentRegister (&d, name, version++, factory);
        CFRelease (name);
        if (c == nullptr || AudioComponentInstanceNew (c, &unit) != noErr) return;
        const Float64 rate = 48000.0;
        for (auto scope : { kAudioUnitScope_Input, kAudioUnitScope_Output }) AudioUnitSetProperty (unit, kAudioUnitProperty_SampleRate, scope, 0, &rate, sizeof (rate));
        const UInt32 frames = 512;
        AudioUnitSetProperty (unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &frames, sizeof (frames));
        const AURenderCallbackStruct cb { pull, this };
        AudioUnitSetProperty (unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof (cb));
        AudioUnitInitialize (unit);
    }
    ~OldAu() { if (unit != nullptr) { AudioUnitUninitialize (unit); AudioComponentInstanceDispose (unit); } }

    static OSStatus pull (void* self, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 n, AudioBufferList* l)
    {
        auto& a = *static_cast<OldAu*> (self);
        for (UInt32 c = 0; c < l->mNumberBuffers; ++c)
        {
            if (l->mBuffers[c].mData == nullptr) l->mBuffers[c].mData = a.in.getWritePointer ((int) c);
            else memcpy (l->mBuffers[c].mData, a.in.getReadPointer ((int) c), n * sizeof (float));
        }
        return noErr;
    }
    void process()
    {
        struct { AudioBufferList l; ::AudioBuffer second; } list;
        list.l.mNumberBuffers = 2;
        for (int c = 0; c < 2; ++c) list.l.mBuffers[c] = { 1, 512 * sizeof (float), out.getWritePointer (c) };
        AudioTimeStamp ts {};
        ts.mSampleTime = time;
        ts.mFlags = kAudioTimeStampSampleTimeValid;
        time += 512;
        AudioUnitRenderActionFlags flags = 0;
        if (AudioUnitRender (unit, &flags, &ts, 0, 512, &list.l) != noErr) { out.clear(); return; }
        for (int c = 0; c < 2; ++c)
            if (list.l.mBuffers[c].mData != out.getWritePointer (c)) out.copyFrom (c, 0, static_cast<const float*> (list.l.mBuffers[c].mData), 512);
    }
    /** As compat::render: a new instance, the same blocks of silence before playback starts (the dither's noise goes on from there). */
    compat::Rendered render (const compat::RenderSpec& spec, const juce::MemoryBlock& state)
    {
        auto silence = [this] (int blocks) { in.clear(); for (int i = 0; i < blocks; ++i) process(); };
        silence (2);
        load (state);
        silence (2);
        st::pumpMessages (0.03);
        silence (2);
        AudioUnitUninitialize (unit);
        AudioUnitInitialize (unit);
        return compat::play (spec, [this] (juce::AudioBuffer<float>& b, int)
        {
            for (int c = 0; c < 2; ++c) in.copyFrom (c, 0, b, c, 0, 512);
            process();
            for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, out, c, 0, 512);
        }, [] (const char*, float) {});
    }

    /** The state it would give its host to save. */
    juce::MemoryBlock save() const
    {
        juce::MemoryBlock mb;
        CFPropertyListRef info = nullptr;
        UInt32 size = sizeof (info);
        if (AudioUnitGetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &info, &size) != noErr) return mb;
        if (const auto own = (CFDataRef) CFDictionaryGetValue ((CFDictionaryRef) info, CFSTR ("jucePluginState")))
            mb.append (CFDataGetBytePtr (own), (size_t) CFDataGetLength (own));
        CFRelease (info);
        return mb;
    }
    bool load (const juce::MemoryBlock& mb) const
    {
        CFPropertyListRef info = nullptr;
        UInt32 size = sizeof (info);
        if (AudioUnitGetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &info, &size) != noErr) return false;
        CFMutableDictionaryRef d = CFDictionaryCreateMutableCopy (nullptr, 0, (CFDictionaryRef) info);
        CFDataRef data = CFDataCreate (nullptr, static_cast<const UInt8*> (mb.getData()), (CFIndex) mb.getSize());
        CFDictionarySetValue (d, CFSTR ("jucePluginState"), data);
        CFPropertyListRef edited = d;
        const auto result = AudioUnitSetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &edited, sizeof (edited));
        CFRelease (data);
        CFRelease (d);
        CFRelease (info);
        return result == noErr;
    }
    double get (const Released::Param& r) const   // normalised; a choice comes back as a step number
    {
        AudioUnitParameterValue v = -1.0f;
        AudioUnitGetParameter (unit, r.hostId, kAudioUnitScope_Global, 0, &v);
        return r.steps > 1 ? v / (float) (r.steps - 1) : v;
    }
    int latency() const
    {
        Float64 seconds = -1.0;
        UInt32 size = sizeof (seconds);
        AudioUnitGetProperty (unit, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &seconds, &size);
        return juce::roundToInt (seconds * 48000.0);
    }
    std::vector<AudioUnitParameterID> list() const
    {
        UInt32 size = 0;
        AudioUnitGetPropertyInfo (unit, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, &size, nullptr);
        std::vector<AudioUnitParameterID> found (size / sizeof (AudioUnitParameterID));
        AudioUnitGetProperty (unit, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, found.data(), &size);
        return found;
    }
};

/** Side by side with the released plug-in itself: it sounds like the references, the same files get saved, sessions of this build
    open there as they were (going back), and random settings sound the same in both. Needs dist/. */
void testOldBinary (const Released& rel)
{
    juce::File au;
    for (auto dir = juce::File (__FILE__).getParentDirectory(); dir != dir.getParentDirectory() && ! au.exists(); dir = dir.getParentDirectory())
        if (const auto f = dir.getChildFile (juce::String ("dist/ST Master ") + kVersion + "/ST Master.component"); f.isDirectory()) au = f;
    if (! au.exists()) { std::cout << "  side by side with " << kVersion << ": skipped (no dist/ST Master " << kVersion << ")\n"; return; }

    std::cout << "  side by side with " << kVersion << " (" << au.getFullPathName() << ")\n";
    OldAu old (au);
    check (old.unit != nullptr, juce::String (kVersion) + " AU loads");
    if (old.unit == nullptr) return;
    check (Saved (old.save()).version == kVersion, juce::String (kVersion) + " AU is that version");

    // AU hosts may list parameters by position: the wrapper sorts them by version hint, then ID
    {
        struct Entry { juce::uint32 id; int hint; };
        std::vector<Entry> now;
        StMasterProcessor p;
        for (auto* q : p.getParameters()) now.push_back ({ hostIdOf (ranged (q)->paramID), q->getVersionHint() });
        std::sort (now.begin(), now.end(), [] (auto a, auto b) { return a.hint != b.hint ? a.hint < b.hint : a.id < b.id; });
        const auto was = old.list();
        check (was.size() <= now.size(), "the AU's parameter list has " + juce::String ((int) now.size()) + " entries, had " + juce::String ((int) was.size()));
        Tally list ("the AU's parameter list begins with the released one");
        for (size_t i = 0; i < was.size(); ++i) list.add (i < now.size() && now[i].id == was[i], "position " + juce::String ((int) i));
    }

    // the references stand for the plug-in people have
    if (sameArithmetic)
    {
        Tally t (juce::String (kVersion) + " sounds like the references made from its source");
        for (auto& spec : compat::renderSpecs())
        {
            if (spec.rate != 48000.0 || spec.block != 512 || spec.channels != 2 || spec.automation) continue;
            if (! spec.silentKey && rel.states.at (spec.state).value.at (ids::external) > 0.5) continue;   // an AU always has the side chain, silent here
            OldAu fresh (au);
            const auto was = fresh.render (spec, session (spec.state));
            const auto& ref = rel.renders.at (spec.name).hashes;
            for (size_t b = 0; b < ref.size(); ++b) t.add (was.hashes[b] == ref[b], juce::String (spec.name) + " block " + juce::String ((int) b));
        }
        std::cout << "    " << t.count - t.bad << " of " << t.count << " blocks of the released AU are the references\n";
    }

    // the same sessions one after another into one old and one new instance: the same file comes out, to the last digit
    {
        StMasterProcessor p;
        Tally t (juce::String (kVersion) + " and this build save the same numbers");
        auto both = [&] (const juce::String& step, const juce::MemoryBlock& toOld, const juce::MemoryBlock& toNew)
        {
            check (old.load (toOld), juce::String (kVersion) + " loads " + step);
            load (p, toNew);
            st::pumpMessages (0.01);
            const auto a = old.save(), b = save (p);
            const Saved was (a), now (b);
            for (auto& r : rel.params)
            {
                const auto it = now.plain.find (r.id);
                if (it == now.plain.end()) t.add (false, step + " " + r.id + " is gone");
                else t.isNear (it->second, was.plain.at (r.id), plainTolerance (r, was.plain.at (r.id), 0.0), step + " " + r.id);
            }
            return std::pair { a, b };
        };
        for (auto& s : compat::sessions())
        {
            const auto [a, b] = both (s.name, session (s.name), session (s.name));
            both ("default", session ("default"), session ("default"));
            both (s.name + " saved again", a, b);
        }
    }

    for (auto& s : compat::sessions())
    {
        const auto what = juce::String (kVersion) + " with the new " + s.name + " session";
        StMasterProcessor p;
        load (p, session (s.name));
        st::pumpMessages (0.005);
        openEditor (p, what);   // adds this build's own window settings
        const auto blob = save (p);
        const Saved now (blob);
        check (old.load (blob), what + " takes it");
        st::pumpMessages (0.02);
        {
            Tally t (what + " has the same values");
            for (auto& r : rel.params)
                if (auto* q = p.apvts.getParameter (r.id)) t.isNear (old.get (r), q->getValue(), kReloadTolerance, r.id);
        }
        const Saved back (old.save());
        check (back.presetName == now.presetName, what + " shows the same preset name");
        {
            Tally t (what + " has the same window settings");
            t.add (true, {});
            for (auto& [name, value] : now.ui) t.add (back.ui.count (name) > 0 && back.ui.at (name) == value, name);
        }
        check (old.latency() == rel.states.at (s.name).latency, what + " latency " + juce::String (old.latency()) + ", was " + juce::String (rel.states.at (s.name).latency));
    }

    // random settings of everything but Bypass, the same session in both. The AU always has a side chain, silent here.
    const compat::RenderSpec spec { "random", "", 48000.0, 512, 2, 2, true, false };
    juce::Random random (4711);
    Tally sound (juce::String (kVersion) + " and this build sound the same with random settings"), latencies (juce::String (kVersion) + " and this build report the same latency with random settings");
    int silent = 0;
    for (int i = 0; i < 28; ++i)
    {
        StMasterProcessor p;
        for (auto* q : p.getParameters()) q->setValueNotifyingHost (random.nextFloat());
        p.param (ids::oversampling).setValueNotifyingHost ((float) (i % limits::numOversampling) / (float) (limits::numOversampling - 1));
        for (auto* q : p.getParameters()) if (! rel.has (ranged (q)->paramID)) q->setValueNotifyingHost (q->getDefaultValue());   // it doesn't know them
        p.param (ids::bypass).setValueNotifyingHost (0.0f);
        p.param (ids::delta).setValueNotifyingHost (i % 4 == 3 ? 1.0f : 0.0f);
        p.param (ids::threshold).setValueNotifyingHost (0.9f * random.nextFloat());      // enough to do: Delta alone is silent otherwise
        p.param (ids::inputGain).setValueNotifyingHost (0.4f + 0.6f * random.nextFloat());
        p.param (ids::external).setValueNotifyingHost (i % 8 == 6 ? 1.0f : 0.0f);   // (never with Delta: a silent key reduces nothing)
        const auto blob = save (p);
        int latency = 0;
        const auto now = compat::render (spec, blob, false, latency, st::pumpMessages);
        OldAu fresh (au);
        const auto was = fresh.render (spec, blob);
        const auto name = "setting " + juce::String (i);
        latencies.isNear (latency, fresh.latency(), 0.0, name);
        if (was.peak < 1.0e-4f) ++silent;
        const auto kept = withOldMakeUp (spec, blob, now);
        for (size_t k = 0; k < kept.size(); ++k) sound.isNear (kept[k], was.kept[k], 1.0e-3 * juce::jmax (1.0f, was.peak), name);
    }
    check (silent == 0, "the random settings can be heard");
    std::cout << "    random settings: " << sound.count - sound.bad << " of " << sound.count << (sameArithmetic ? " blocks identical\n" : " samples close enough\n");
}
#endif
} // namespace

/** Returns the number of failures; adds the number of checks to `numChecks`. Needs a ScopedJuceInitialiser_GUI. */
int runStateCompat (int& numChecks)
{
    std::cout << std::unitbuf << "State compatibility with released versions\n";   // shown up to the end even if something crashes
    checks = failures = comparisons = 0;
    const Released released;
    testParameters (released);
    testStates (released);
    testSameWork (released);
    testAbAndUndo (released);
    testPresets (released);
    testPresetFolder (released);
    testOddStates (released);
    testSound (released);
   #if JUCE_MAC
    testOldBinary (released);
   #endif
    std::cout << "  " << checks << " checks (" << comparisons << " single comparisons), " << failures << " failures\n";
    numChecks += checks;
    return failures;
}
