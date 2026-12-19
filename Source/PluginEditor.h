#pragma once
#include "PluginProcessor.h"
#include "ui/Display.h"
#include "ui/Meters.h"
#include "ui/Panels.h"

class StMasterEditor : public st::EditorBase
{
public:
    explicit StMasterEditor (StMasterProcessor&);
    ~StMasterEditor() override;

    static constexpr int designWidth = 1040, designHeight = 690;
    static constexpr int displayY = 44, footerHeight = 40, panelMargin = 12;

    // tests / snapshots
    void openDither() { if (dither == nullptr) toggleDither(); }
    void openPenalty() { if (penalty == nullptr) togglePenalty(); }
    stmaster::MeterPanel& getMeterPanel() noexcept { return meters; }
    stmaster::WaveDisplay& getDisplay() noexcept { return display; }
    stmaster::ControlTray& getTray() noexcept { return tray; }
    st::HeaderBar& getHeader() noexcept { return header; }
    /** Recording / tests: stops the display clock; frames are then advanced with stepFrame (deterministic). */
    void driveFramesManually() { clock.reset(); }
    void stepFrame (double dt) { onFrame (dt); }

    void mouseDown (const juce::MouseEvent&) override;

private:
    StMasterProcessor& proc;
    stmaster::WaveDisplay display;
    st::FrostPane leftGlass, rightGlass;   // the display shows through them, blurred
    stmaster::MeterPanel meters;
    stmaster::ControlTray tray;
    stmaster::FooterBar footer;
    std::unique_ptr<stmaster::DitherPopover> dither;
    std::unique_ptr<stmaster::PenaltyPopover> penalty;
    st::Animated ditherFade, penaltyFade, dim;
    std::unique_ptr<st::FrameClock> clock;
    juce::Image backdrop;
    float backdropScale = 0.0f;

    void layout (juce::Rectangle<int> body) override;
    void paintBackground (juce::Graphics&, juce::Rectangle<int> area) override;
    void paintOverlay (juce::Graphics&, juce::Rectangle<int> area) override;
    void onFrame (double dt);
    void placeMeters();
    std::function<void (juce::Graphics&, juce::Rectangle<int>)> backdropBehind();
    void toggleDither();
    void togglePenalty();
    void placePopovers();
    void closePopover (bool isDither);
};
