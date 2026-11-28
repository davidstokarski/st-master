#pragma once
#include "../PluginProcessor.h"
#include "Style.h"

namespace stmaster
{

/** The chain between Transients and Sustain (bound to link_lock): when on, the two knobs move together. */
class ChainButton : public juce::Button
{
public:
    explicit ChainButton (StMasterProcessor&);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void clicked() override;
private:
    StMasterProcessor& proc;
};

//==============================================================================
/** The controls, floating over the lower left of the display: a translucent glass bar with Balance (the hero knob),
    Smooth and Release, then the channel link pair (Transients, the chain, Sustain). */
class ControlTray : public juce::Component,
                    private juce::AudioProcessorValueTreeState::Listener,
                    private juce::AsyncUpdater,
                    private juce::Timer
{
public:
    explicit ControlTray (StMasterProcessor&);
    ~ControlTray() override;
    static constexpr int width = 514, height = 150;

    void paint (juce::Graphics&) override;
    void resized() override;
    st::Knob* getKnob (const juce::String& paramId) const;

private:
    StMasterProcessor& proc;
    std::vector<std::unique_ptr<st::Knob>> knobs;
    ChainButton chain;
    juce::Rectangle<float> box;
    std::vector<float> dividers;
    float lastT = 0.0f, lastS = 0.0f;
    bool syncing = false, lastLock = true;

    st::Knob& knob (const juce::String& id, const char* label, st::Knob::Size, st::Knob::Look, const char* tip);
    void parameterChanged (const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override;
    void timerCallback() override;
};

//==============================================================================
/** Footer: Oversampling, True Peak, Dither, DC, 1:1, EXT on the left; Global Lock, In, Out and Bypass on the right.
    A key lights up in the accent colour while it's on. */
class FooterBar : public juce::Component, private juce::Timer
{
public:
    explicit FooterBar (StMasterProcessor&);
    ~FooterBar() override { stopTimer(); }
    std::function<void()> onDither;
    juce::Rectangle<int> getDitherAnchor() const { return dither.getBounds(); }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    StMasterProcessor& proc;
    st::Dropdown oversampling;
    st::ToggleChip truePeak, dc, unity, external, bypass;
    st::FlatButton dither { "", "Dither for the bit depth you export to (click for bit depth and noise shaping)" };
    st::FlatButton lock { "", "" };
    st::NumberBox input, output;
    std::vector<float> dividers;
    juce::String lastDither;
    bool lastLock = true, lastSc = false;

    void timerCallback() override;
    void refresh();
};

//==============================================================================
/** Dither: bit depth (Off, 16..24) and noise shaping, kept open while you compare. */
class DitherPopover : public st::Popover
{
public:
    explicit DitherPopover (StMasterProcessor&);
    static constexpr int panelWidth = 440, panelHeight = 176;

private:
    StMasterProcessor& proc;
    st::Segmented bits, shaping;
    void layoutContent (juce::Rectangle<int>) override;
    void paintContent (juce::Graphics&) override;
    juce::Rectangle<int> bitsRow, shapingRow, noteRow;
};

//==============================================================================
/** Loudness Penalty: how seven streaming services will change the track's level on playback (red = turned down,
    green = turned up), from the integrated loudness and true peak; click one to hear the track at that level. Closing
    it ends the preview. */
class PenaltyPopover : public st::Popover, private juce::Timer
{
public:
    explicit PenaltyPopover (StMasterProcessor&);
    ~PenaltyPopover() override;
    static constexpr int rowHeight = 30, panelWidth = 380, panelHeight = 7 * rowHeight + 96;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    StMasterProcessor& proc;
    int hover = -1;
    juce::Rectangle<int> list, status;
    void layoutContent (juce::Rectangle<int>) override;
    void paintContent (juce::Graphics&) override;
    int rowAt (juce::Point<int>) const;
    void timerCallback() override { repaint(); }
};

} // namespace stmaster
