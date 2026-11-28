// Use-case videos of the real editor (website), on the shell's video kit (st_shell/testing/st_video.h): a
// synthesized mix plays through the processor while a scripted pointer works the UI.
//   StMasterPluginTests --usecases <dir> [scene ...]   ->  <dir>/st-master-<scene>.mp4 (+ poster .jpg)
// Scenes: loud-master, delta-listen, streaming-check, and reel (pointer-free, for the website reel).
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <st_shell/testing/st_video.h>

using st::video::Director;
using st::video::Music;
using st::video::Scene;
using namespace stmaster;

namespace
{
StMasterEditor* editorOf (Director& d) { return dynamic_cast<StMasterEditor*> (&d.editor); }

/** The threshold readout (left end of the threshold line), in editor coordinates. */
juce::Point<float> readout (Director& d)
{
    auto* e = editorOf (d);
    auto& disp = e->getDisplay();
    const float th = dynamic_cast<StMasterProcessor&> (d.processor).getThresholdDb();
    return d.pointIn (disp, { 51.0f, disp.dbToY (th) });
}

/** The Delta (headphones) button next to the readout. */
juce::Point<float> deltaButton (Director& d) { return readout (d).translated (56.0f + 13.0f, 1.0f); }

void mix (Music& m)
{
    m.drums = 1.0f; m.bass = 0.9f; m.pad = 0.6f; m.vocal = 0.7f; m.rooms = 0.3f;
}

std::vector<Scene> scenes()
{
    std::vector<Scene> v;

    // 1. Push a master: drag the threshold down until the red appears, then more Balance for punch
    v.push_back ({ "loud-master", 14.0, [] (juce::AudioProcessor& p, Music& m)
    {
        st::video::setParam (p, ids::inputGain, 3.0f);
        st::video::setParam (p, ids::threshold, -0.5f);
        st::video::setParam (p, ids::balance, 40.0f);
        mix (m);
    }, [] (Director& dir)
    {
        dir.wait (1.4);
        dir.move ([&dir] { return readout (dir); }, 1.0);
        dir.dragBy ({ 0.0f, 52.0f }, 2.0);                         // threshold down: louder, red peaks at the top
        dir.wait (1.2);
        dir.move ([&dir] { return dir.controlCentre (ids::balance); }, 1.0);
        dir.dragBy ({ 0.0f, -38.0f }, 1.4);                        // more clipping: punchier, denser
        dir.wait (3.0);
    } });

    // 2. Hear only what is removed: Delta, then soften the clipping with Smooth while listening
    v.push_back ({ "delta-listen", 14.0, [] (juce::AudioProcessor& p, Music& m)
    {
        st::video::setParam (p, ids::inputGain, 3.0f);
        st::video::setParam (p, ids::threshold, -4.5f);
        st::video::setParam (p, ids::balance, 75.0f);
        mix (m);
    }, [] (Director& dir)
    {
        dir.wait (1.2);
        dir.move ([&dir] { return readout (dir); }, 1.0);           // hovering shows the headphones
        dir.wait (0.5);
        dir.move ([&dir] { return deltaButton (dir); }, 0.5);
        dir.click();                                               // Delta on
        dir.wait (2.4);
        dir.move ([&dir] { return dir.controlCentre (ids::smooth); }, 1.1);
        dir.dragBy ({ 0.0f, -34.0f }, 1.4);                        // more Smooth: less grit in what's removed
        dir.wait (1.0);
        dir.move ([&dir] { return deltaButton (dir); }, 1.0);
        dir.click();                                               // Delta off
        dir.wait (2.0);
    } });

    // 3. Check the master for streaming: loudness readings, then the Loudness Penalty preview
    v.push_back ({ "streaming-check", 16.0, [] (juce::AudioProcessor& p, Music& m)
    {
        st::video::setParam (p, ids::inputGain, 3.0f);
        st::video::setParam (p, ids::threshold, -4.5f);
        st::video::setParam (p, ids::output, -1.0f);
        st::video::setParam (p, ids::truePeak, 1.0f);
        if (auto* sp = dynamic_cast<StMasterProcessor*> (&p)) sp->uiState.setProperty ("loudnessOpen", false, nullptr);
        mix (m);
    }, [] (Director& dir)
    {
        dir.wait (1.2);
        dir.move ([&dir] { auto& m = editorOf (dir)->getMeterPanel(); return dir.pointIn (m, m.getTab().getCentre()); }, 1.2);
        dir.click();                                               // open the loudness readings
        dir.wait (5.0);                                            // LUFS settle; penalties need 10 s of audio
        dir.move ([&dir] { return dir.centreOf (dir.findType<st::PillButton> ([] (st::PillButton& b) { return b.getButtonText() == "Loudness Penalty"; })); }, 1.2);
        dir.click();
        dir.wait (1.6);
        dir.move ([&dir]
        {
            auto* pop = dir.findType<PenaltyPopover>();
            if (pop == nullptr) return dir.ptr.pos;
            const auto c = pop->getContentBounds();
            return dir.pointIn (*pop, { (float) c.getX() + 60.0f, (float) c.getY() + PenaltyPopover::rowHeight * 0.5f });
        }, 1.0);
        dir.click();                                               // hear it at Spotify's level
        dir.wait (3.5);
    } });

    // 4. The website reel's ST Master segment: a loud master scrolling by, no pointer (it waits off screen).
    v.push_back ({ "reel", 7.0, [] (juce::AudioProcessor& p, Music& m)
    {
        st::video::setParam (p, ids::inputGain, 3.0f);
        st::video::setParam (p, ids::threshold, -4.5f);
        st::video::setParam (p, ids::balance, 62.0f);
        mix (m);
    }, [] (Director& dir)
    {
        dir.move ([] { return juce::Point<float> (-200.0f, -200.0f); }, 0.01);
        dir.wait (7.0);
    } });
    return v;
}
}

int runUseCaseVideos (int argc, char** argv);
int runUseCaseVideos (int argc, char** argv)
{
    return st::video::run (argc, argv, "st-master", [] { return std::make_unique<StMasterProcessor>(); }, scenes(), "--usecases");
}
