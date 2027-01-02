// Editor snapshots: StMasterPluginTests --snapshot <dir> renders the editor in its important states as PNGs (2x).
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <st_shell/testing/st_test_app.h>

using namespace stmaster;

namespace
{
void setParam (StMasterProcessor& p, const juce::String& id, float plain)
{
    auto& prm = p.param (id);
    prm.setValueNotifyingHost (prm.convertTo0to1 (plain));
}

/** Music-ish signal with drums, bass and a pad, streamed block by block. */
void feed (StMasterProcessor& p, int blocks, int blockSize, float gain = 1.3f)
{
    static int64_t clock = 0;
    static juce::Random rng (3);
    juce::AudioBuffer<float> buf (2, blockSize);
    juce::MidiBuffer midi;
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const int64_t n = clock + i;
            const double t = (double) n / 48000.0;
            const int beat = (int) (n % 24000);
            const bool kick = (n / 24000) % 2 == 0;
            const double bt = beat / 48000.0;
            double drum = 0.0;
            if (kick) drum = 0.9 * std::sin (juce::MathConstants<double>::twoPi * (50.0 + 90.0 * std::exp (-bt * 30.0)) * bt) * std::exp (-bt * 7.0);
            else drum = (rng.nextFloat() * 2.0f - 1.0f) * 0.7 * std::exp (-bt * 22.0) + 0.4 * std::sin (juce::MathConstants<double>::twoPi * 190.0 * bt) * std::exp (-bt * 18.0);
            const double bass = 0.3 * std::sin (juce::MathConstants<double>::twoPi * 55.0 * t) * (0.7 + 0.3 * std::sin (t * 2.1));
            const double pad = 0.1 * (std::sin (juce::MathConstants<double>::twoPi * 220.0 * t) + std::sin (juce::MathConstants<double>::twoPi * 330.0 * t))
                               * (0.6 + 0.4 * std::sin (t * 0.7));
            const double hat = ((n % 12000) < 2000) ? (rng.nextFloat() * 2.0f - 1.0f) * 0.25 * std::exp (-(double) (n % 12000) / 300.0) : 0.0;
            buf.setSample (0, i, (float) (gain * 0.55 * (drum + bass + pad)));
            buf.setSample (1, i, (float) (gain * 0.55 * (drum + bass + 0.8 * pad + hat)));
        }
        clock += blockSize;
        p.processBlock (buf, midi);
    }
}

struct Snapshotter : juce::Timer
{
    struct Job { std::function<void()> setup; juce::String name; float scale = 1.0f;
                 std::function<void (StMasterEditor&)> afterOpen; int ticks = 70; };
    StMasterProcessor& p;
    juce::File dir;
    std::vector<Job> jobs;
    size_t index = 0;
    int ticks = 0;
    bool opened = false;
    std::unique_ptr<juce::AudioProcessorEditor> ed;

    Snapshotter (StMasterProcessor& proc, juce::File d) : p (proc), dir (d) {}

    void timerCallback() override
    {
        if (ed == nullptr)
        {
            if (index >= jobs.size()) { stopTimer(); juce::JUCEApplicationBase::quit(); return; }
            p.setGlobalLock (false);   // a full reset between jobs, then the default lock
            p.presets.loadPreset (0);
            for (auto& id : getSessionParameters()) setParam (p, id, 0.0f);      // no preset touches these
            p.setGlobalLock (true);
            p.uiState.setProperty ("loudnessOpen", false, nullptr);
            setParam (p, ids::threshold, -6.0f);
            if (jobs[index].setup) jobs[index].setup();
            p.applyPendingChanges();
            p.resetLoudness();
            feed (p, jobs[index].name.contains ("penalty") ? 1200 : 600, 512);   // history full, loudness settled (penalty: > 10 s)
            ed.reset (p.createEditor());
            ed->setSize (juce::roundToInt ((float) StMasterEditor::designWidth * jobs[index].scale),
                         juce::roundToInt ((float) StMasterEditor::designHeight * jobs[index].scale));
            dynamic_cast<StMasterEditor*> (ed.get())->driveFramesManually();   // the same picture in every run
            ticks = 0;
            opened = false;
        }

        feed (p, 2, 400);
        dynamic_cast<StMasterEditor*> (ed.get())->stepFrame (800.0 / 48000.0);
        if (! opened && ticks > 6 && jobs[index].afterOpen)
            if (auto* e = dynamic_cast<StMasterEditor*> (ed.get())) { jobs[index].afterOpen (*e); opened = true; }

        if (++ticks > jobs[index].ticks)
        {
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
            auto file = dir.getChildFile (jobs[index].name + ".png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            juce::PNGImageFormat().writeImageToStream (img, out);
            std::cout << "wrote " << file.getFullPathName() << "\n";
            ed.reset();
            ++index;
        }
    }
};

juce::File snapshotDir;

struct SnapshotApp : juce::JUCEApplicationBase
{
    std::unique_ptr<StMasterProcessor> proc;
    std::unique_ptr<Snapshotter> snap;

    const juce::String getApplicationName() override { return "StMasterSnapshots"; }
    const juce::String getApplicationVersion() override { return "1"; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void anotherInstanceStarted (const juce::String&) override {}
    void suspended() override {}
    void resumed() override {}
    void systemRequestedQuit() override { quit(); }
    void unhandledException (const std::exception*, const juce::String&, int) override {}
    void shutdown() override { snap.reset(); proc.reset(); }

    void initialise (const juce::String&) override
    {
        proc = std::make_unique<StMasterProcessor>();
        auto& p = *proc;
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        snapshotDir.createDirectory();

        snap = std::make_unique<Snapshotter> (p, snapshotDir);
        snap->jobs.push_back ({ {}, "01_default", 1.0f, {} });
        snap->jobs.push_back ({ [&p] { p.uiState.setProperty ("loudnessOpen", true, nullptr); setParam (p, ids::threshold, -8.0f); setParam (p, ids::balance, 70.0f); },
                                "02_loudness", 1.0f, {}, 90 });
        snap->jobs.push_back ({ [&p] { p.uiState.setProperty ("loudnessOpen", true, nullptr); setParam (p, ids::threshold, -8.0f); },
                                "03_penalty", 1.0f, [] (StMasterEditor& e) { e.openPenalty(); }, 90 });
        snap->jobs.push_back ({ [&p] { setParam (p, ids::dither, 1.0f); setParam (p, ids::noiseShaping, 2.0f); },
                                "04_dither", 1.0f, [] (StMasterEditor& e) { e.openDither(); }, 80 });
        snap->jobs.push_back ({ [&p] { setParam (p, ids::threshold, -4.0f); },
                                "05_delta_hover", 1.0f, [] (StMasterEditor& e) { e.getDisplay().setHoverReadout (true); }, 60 });
        snap->jobs.push_back ({ [&p] { setParam (p, ids::bypass, 1.0f); }, "06_bypass", 1.0f, {} });
        snap->jobs.push_back ({ [&p] { setParam (p, ids::threshold, -10.0f); setParam (p, ids::balance, 100.0f); setParam (p, ids::linkLock, 0.0f);
                                       setParam (p, ids::sustainLink, 70.0f); }, "07_clip_small", 0.75f, {} });
        snap->jobs.push_back ({ [&p]
        {
            // a few named edits, one undone: the undo history list
            p.apvts.state.getChildWithProperty ("id", ids::threshold).setProperty ("value", -6.0f, nullptr);
            // written to the state tree directly, so each edit is its own undo step without a message loop in between
            for (auto [id, v] : { std::pair<const char*, float> { "balance", 62.0f }, { "smooth", 0.4f }, { "release", 0.3f }, { "output", -1.0f } })
            {
                auto& prm = p.param (id);
                p.undoManager.beginNewTransaction();
                p.apvts.state.getChildWithProperty ("id", id).setProperty ("value", v, &p.undoManager);
                auto text = prm.getText (prm.convertTo0to1 (v), 32);
                if (! text.endsWith (prm.getLabel())) text << " " << prm.getLabel();
                p.undoManager.setCurrentTransactionName (prm.getName (48) + "  " + text);
            }
        }, "08_undo_history", 1.0f, [&p] (StMasterEditor& e)
        {
            p.undoManager.undo();
            e.getHeader().showUndoHistory();
            if (auto* h = e.getHeader().getUndoHistory()) h->setKeepOpen (true);
        }, 60 });
        snap->jobs.push_back ({ [&p] { setParam (p, ids::delta, 1.0f); setParam (p, ids::threshold, -9.0f); }, "09_delta_on", 1.0f, {} });
        snap->jobs.push_back ({ [&p] { p.uiState.setProperty ("loudnessOpen", true, nullptr); setParam (p, ids::threshold, -14.0f); setParam (p, ids::smooth, 60.0f); },
                                "10_busy_small", 0.75f, {} });
        // the longest texts in the footer
        for (const float scale : { 1.0f, 0.75f })
            snap->jobs.push_back ({ [&p] { p.setGlobalLock (false); setParam (p, ids::oversampling, 6.0f); setParam (p, ids::lookahead, 10.0f); setParam (p, ids::dither, 5.0f);
                                           setParam (p, ids::noiseShaping, 3.0f); setParam (p, ids::inputGain, -12.5f); setParam (p, ids::output, -10.25f); },
                                    scale < 1.0f ? "12_footer_small" : "11_footer", scale, {} });
        snap->startTimerHz (60);
    }
};

juce::JUCEApplicationBase* createSnapshotApp() { return new SnapshotApp(); }
}

int runSnapshots (int argc, char** argv)
{
    juce::StringArray args (argv + 1, argc - 1);
    snapshotDir = juce::File (args[args.indexOf ("--snapshot") + 1]);
    juce::JUCEApplicationBase::createInstance = &createSnapshotApp;
    return st::runTestApp (argc, argv);
}
