// Saves sessions, tables and reference audio with the source of a released ST Master (see CMakeLists.txt here).
//   CFFIXED_USER_HOME=<empty folder> capture <outdir>
// Writes the files listed in ../README.md: the sessions (what getStateInformation gives a host) and a user preset in a zip,
// tables of the parameters, their values and the factory presets, and the reference sound.
#include "../../StateCompatShared.h"
#include <CoreFoundation/CoreFoundation.h>

using namespace stmaster;

namespace
{
void pump (double seconds) { CFRunLoopRunInMode (kCFRunLoopDefaultMode, seconds, false); }
[[noreturn]] void die (const juce::String& s) { std::cout << "ERROR " << s << std::endl; std::_Exit (1); }

juce::MemoryBlock save (StMasterProcessor& p) { juce::MemoryBlock mb; p.getStateInformation (mb); return mb; }
void load (StMasterProcessor& p, const juce::MemoryBlock& mb) { p.setStateInformation (mb.getData(), (int) mb.getSize()); }
juce::String csv (const juce::String& s) { return "\"" + s.replace ("\"", "\"\"") + "\""; }
/** Enough digits to get the same float back. */
juce::String exact (double v) { char b[40]; std::snprintf (b, sizeof (b), "%.9g", v); return b; }
juce::String hex (juce::uint32 h) { return juce::String::toHexString ((juce::int64) h); }

/** "normalised|plain" of every parameter. */
juce::String values (StMasterProcessor& p)
{
    juce::String s;
    for (auto* q : p.getParameters())
    {
        auto* r = dynamic_cast<juce::RangedAudioParameter*> (q);
        s << "," << exact (r->getValue()) << "|" << exact (p.apvts.getRawParameterValue (r->paramID)->load());
    }
    return s;
}
void write (const juce::File& f, const juce::String& s) { if (! f.replaceWithText (s, false, false, "\n")) die ("can't write " + f.getFullPathName()); }
void writePacked (const juce::File& f, const void* data, size_t size)
{
    juce::MemoryOutputStream out;
    {
        juce::GZIPCompressorOutputStream z (out, 9, juce::GZIPCompressorOutputStream::windowBitsGZIP);
        z.write (data, size);
    }
    if (! f.replaceWithData (out.getData(), out.getDataSize())) die ("can't write " + f.getFullPathName());
}
}

int main (int argc, char** argv)
{
    if (argc < 2 || juce::SystemStats::getEnvironmentVariable ("CFFIXED_USER_HOME", {}).isEmpty()) die ("CFFIXED_USER_HOME=<empty folder> capture <outdir>");
    juce::ScopedJuceInitialiser_GUI gui;
    const auto dir = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (argv[1]));
    dir.createDirectory();
    juce::ZipFile::Builder zip;
    const auto pack = [&zip] (const juce::String& name, const juce::MemoryBlock& mb)
    {
        zip.addEntry (std::make_unique<juce::MemoryInputStream> (mb, true), 9, name, juce::Time (2026, 0, 1, 0, 0, 0, 0, false));
    };

    // what hosts see
    {
        StMasterProcessor p;
        juce::String t ("index,id,name,label,group,min,max,interval,skew,default,default_plain,steps,automatable,hint,host_id");
        const int points[] = { 0, 10, 25, 50, 75, 90, 100 };
        for (int x : points) t << ",text_" << x << ",typed_" << x;
        t << ",choices\n";
        for (auto* q : p.getParameters())
        {
            auto* r = dynamic_cast<juce::RangedAudioParameter*> (q);
            const auto& range = r->getNormalisableRange();
            const auto groups = p.getParameterTree().getGroupsForParameter (q);
            const int steps = q->isDiscrete() ? q->getNumSteps() : 0;
            t << q->getParameterIndex() << "," << r->paramID << "," << csv (q->getName (200)) << "," << csv (q->getLabel()) << "," << (groups.isEmpty() ? juce::String() : groups.getLast()->getID())
              << "," << exact (range.start) << "," << exact (range.end) << "," << exact (range.interval) << "," << exact (range.skew)
              << "," << exact (q->getDefaultValue()) << "," << exact (r->convertFrom0to1 (q->getDefaultValue())) << "," << steps << "," << (q->isAutomatable() ? 1 : 0)
              << "," << q->getVersionHint() << "," << juce::String ((juce::uint32) r->paramID.hashCode() & 0x7fffffffu);
            for (int x : points)
            {
                const auto text = q->getText ((float) x * 0.01f, 200);
                t << "," << csv (text) << "," << exact (q->getValueForText (text));
            }
            juce::StringArray choices;
            for (int k = 0; k < steps; ++k) choices.add (q->getText ((float) k / (float) juce::jmax (1, steps - 1), 200));
            t << "," << csv (choices.joinIntoString ("|")) << "\n";
        }
        write (dir.getChildFile ("released-params.csv"), t);

        juce::String f ("index,name,category,param,plain\n");
        const auto& list = p.presets.getPresets();
        const auto init = list[0].state;
        for (size_t i = 0; i < list.size(); ++i)
        {
            if (! list[i].isFactory) die ("the home folder has presets");
            const auto head = juce::String ((int) i) + "," + csv (list[i].name) + "," + csv (list[i].category) + ",";
            bool any = false;
            for (const auto& c : list[i].state)
                if (const auto v = (double) c["value"]; std::abs (v - (double) init.getChildWithProperty ("id", c["id"])["value"]) > 1.0e-5) { f << head << c["id"].toString() << "," << exact (v) << "\n"; any = true; }
            if (! any) f << head << ",\n";
        }
        write (dir.getChildFile ("released-presets.csv"), f);
    }

    // the sessions, and what this version has after loading them
    std::map<juce::String, juce::MemoryBlock> blobs;
    juce::String t ("state,latency,preset,resaved");
    { StMasterProcessor p; for (auto* q : p.getParameters()) t << "," << dynamic_cast<juce::RangedAudioParameter*> (q)->paramID; }
    t << "\n";
    for (auto& s : compat::sessions())
    {
        {
            StMasterProcessor p;
            compat::prepare (p);
            s.make (p);
            pump (0.05);
            blobs[s.name] = save (p);
        }
        pack (s.name + ".state", blobs[s.name]);
        juce::String closed, open;
        for (const bool editor : { false, true })
        {
            StMasterProcessor p;
            compat::prepare (p);
            std::unique_ptr<juce::AudioProcessorEditor> ed (editor ? p.createEditor() : nullptr);
            pump (0.02);
            load (p, blobs[s.name]);
            pump (0.1);
            const auto xml = compat::stateXml (save (p));
            (editor ? open : closed) << "," << p.getLatencySamples() << "," << csv (p.presets.getCurrentName())
                                     << "," << hex (compat::fnv (xml.toRawUTF8(), xml.getNumBytesAsUTF8())) << values (p) << "\n";
        }
        t << s.name << closed;
        if (open != closed) t << s.name << "+editor" << open;   // the chain moves Sustain when the window is open
    }
    write (dir.getChildFile ("released-values.csv"), t);

    const auto preset = StMasterProcessor().presets.getUserDirectory().getChildFile ("My Master.stpreset");
    juce::MemoryBlock user;
    if (! preset.loadFileAsData (user)) die ("no user preset " + preset.getFullPathName());
    pack ("user.stpreset", user);
    {
        const auto file = dir.getChildFile ("sessions-" + juce::String (ST_PRODUCT_VERSION) + ".zip");
        file.deleteFile();
        juce::FileOutputStream out (file);
        if (! zip.writeToStream (out, nullptr)) die ("can't write " + file.getFullPathName());
    }

    // the sound
    juce::String r ("render,latency,hash of each block\n");
    juce::MemoryOutputStream kept;
    for (auto& spec : compat::renderSpecs())
    {
        int latency = 0, again = 0;
        const auto a = compat::render (spec, blobs.at (spec.state), false, latency, pump);
        const auto b = compat::render (spec, blobs.at (spec.state), true, again, pump);
        if (a.hashes != b.hashes || latency != again) die (juce::String (spec.name) + " isn't the same twice");
        r << spec.name << "," << latency;
        for (auto h : a.hashes) r << "," << hex (h);
        r << "\n";
        kept.write (a.kept.data(), a.kept.size() * sizeof (float));
        std::cout << spec.name << ": latency " << latency << ", peak " << a.peak << std::endl;
    }
    writePacked (dir.getChildFile ("released-renders.csv.gz"), r.toRawUTF8(), r.getNumBytesAsUTF8());
    writePacked (dir.getChildFile ("released-renders.f32.gz"), kept.getData(), kept.getDataSize());
    std::cout << blobs.size() << " sessions, " << compat::renderSpecs().size() << " renders" << std::endl;
    return 0;
}
