#pragma once
#include "../PluginProcessor.h"
#include "Style.h"

namespace stmaster
{

//==============================================================================
/** The knob of the glass panels: st::Knob with every gesture, drawn as a dark face in a thin open outline with a warm
    white value arc (a dot at the minimum). The caption turns into the value while the knob is hovered or dragged. */
class PanelKnob : public st::Knob
{
public:
    PanelKnob (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& label, float radius);
    /** Puts the middle of the face and the foot of the caption here (parent coordinates). */
    void place (float centreX, float centreY, float captionBaseline, int width);
    void paint (juce::Graphics&) override;

protected:
    /** Drawn on the face, over the value arc. */
    virtual void paintFace (juce::Graphics&) {}
    const float radius;
    juce::Point<float> centre;

private:
    const juce::String caption;
    float baseline = 0.0f;
    juce::String valueText() const;
    static constexpr float captionFoot = 6.4f;   // st::Knob opens its text field in the lowest 20 px: centred on the caption
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelKnob)
};

//==============================================================================
/** Balance: its face draws one peak. The dashed purple line is the peak coming in, the warm white shape what comes out:
    rounded at 0 % (Limit), cut flat at 100 % (Clip). The shape follows the value softly, whoever moves it. */
class BalanceKnob : public PanelKnob
{
public:
    explicit BalanceKnob (StMasterProcessor&);
    void tick (double dt);
    void paint (juce::Graphics&) override;

private:
    st::Animated shape;
    void paintFace (juce::Graphics&) override;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BalanceKnob)
};

//==============================================================================
/** The large Threshold dial between the panels: an st::Knob in every gesture, with the value written in the middle.
    The 73 ticks around it are a meter (0..12 dB), lit by the live gain reduction, which is also written in the open
    bottom. Only the ticks and the text that change are repainted. */
class ThresholdDial : public st::Knob
{
public:
    explicit ThresholdDial (StMasterProcessor&);
    static constexpr int width = 204, height = 203;
    static constexpr float centreY = 105.0f, outerRadius = 76.8f;

    void tick (double dt);
    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
    void childBoundsChanged (juce::Component*) override;

private:
    st::LiveLevels live;
    static constexpr int numTicks = 73;
    static constexpr float fullScaleDb = 12.0f;
    float lit = 0.0f;                // ticks lit, with a fraction for the one that is fading in
    juce::String liveText { "GR 0.0" };
    double sinceText = 1.0;
    juce::Image base;                // shadow, disc, unlit ticks and face for one pixel scale
    float baseScale = 0.0f;
    // the display beside it moves in every frame, and then the window draws the dial again: it is kept as pictures
    st::StillPicture<std::pair<float, int>> stillDial;             // the value; hovered or dragged, being typed
    st::StillPicture<std::pair<float, juce::String>> stillLive;    // the lit ticks and the number

    static juce::Point<float> middle() { return { (float) width * 0.5f, centreY }; }
    void renderBase (float scale);
    void paintStill (juce::Graphics&);
    void paintLive (juce::Graphics&) const;
    static void addTick (juce::Path&, int index);
    static juce::Rectangle<int> tickArea (int first, int last);
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThresholdDial)
};

//==============================================================================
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
/** The controls at the bottom of the display: what sits on the two glass panels (Balance, Smooth and Release left; the
    channel link pair Transients, chain, Sustain right) and the Threshold dial between them. The frosted glass itself
    belongs to the editor (getGlassBounds), which also calls tick() every frame. */
class ControlTray : public juce::Component,
                    private juce::AudioProcessorValueTreeState::Listener,
                    private juce::AsyncUpdater,
                    private juce::Timer
{
public:
    explicit ControlTray (StMasterProcessor&);
    ~ControlTray() override;
    static constexpr int width = 656, height = ThresholdDial::height;
    static constexpr float glassRadius = 16.0f;

    void tick (double dt) { dial->tick (dt); balance->tick (dt); }
    void resized() override;
    st::Knob* getKnob (const juce::String& paramId) const;
    /** The two sheets of glass, 0 = left, 1 = right (local coordinates). */
    static juce::Rectangle<int> getGlassBounds (int side) { return { side == 0 ? 16 : 333, 83, 307, 107 }; }

private:
    /** The controls of one sheet of glass, cached as an image: the live dial next to them never redraws them. */
    struct Side : public juce::Component
    {
        Side() { setBufferedToImage (true); }
    };

    StMasterProcessor& proc;
    Side left, right;
    std::vector<std::unique_ptr<st::Knob>> knobs;
    ThresholdDial* dial = nullptr;     // two of the knobs
    BalanceKnob* balance = nullptr;
    ChainButton chain;
    float lastT = 0.0f, lastS = 0.0f;
    bool syncing = false, lastLock = true;

    void add (juce::Component& parent, std::unique_ptr<st::Knob>, const char* tip);
    void parameterChanged (const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override;
    void timerCallback() override;
};

//==============================================================================
/** A footer key: plain text; while it's on it lights up in warm white with a small bar on the top edge. */
class FooterKey : public st::ToggleChip
{
public:
    FooterKey (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& t) : st::ToggleChip (p, um, t), text (t) {}
    void paint (juce::Graphics&) override;
private:
    const juce::String text;
};

/** The limiter's lookahead: a number like In and Out, but out of the wheel's reach, because it changes the latency. Its menu has the
    times that are steady down to a round bass frequency. */
class LookaheadBox : public st::NumberBox
{
public:
    LookaheadBox (juce::RangedAudioParameter&, juce::UndoManager*);
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}
};

/** Footer: Oversampling, Lookahead, True Peak, Dither, DC, 1:1, EXT on the left; Global Lock, In, Out and Bypass on the right. */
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
    LookaheadBox lookahead;
    FooterKey truePeak, dc, unity, external, bypass;
    st::FlatButton dither { "", "Dither for the bit depth you export to (click for bit depth and noise shaping)" };
    st::FlatButton lock { "", "" };
    st::NumberBox input, output;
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
    st::Segmented bits, shaping;
    void layoutContent (juce::Rectangle<int>) override;
    void paintContent (juce::Graphics&) override;
    juce::Rectangle<int> bitsRow, shapingRow, noteRow;
};

//==============================================================================
/** Loudness Penalty: how seven streaming services will change the track's level on playback (coral = turned
    down, blue = turned up), from the integrated loudness and true peak; click one to hear the track at that level.
    Closing it ends the preview. */
class PenaltyPopover : public st::Popover
{
public:
    explicit PenaltyPopover (StMasterProcessor&);
    ~PenaltyPopover() override;
    static constexpr int rowHeight = 30, panelWidth = 380, panelHeight = 7 * rowHeight + 96;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    /** Looks at the measurement and repaints the texts that changed (the owner calls it when there is a new one). */
    void refresh();

private:
    StMasterProcessor& proc;
    int hover = -1;
    struct Value
    {
        juce::String text;
        int direction = 0;       // -1 turned down, 1 turned up
        bool operator== (const Value&) const = default;
    };
    std::array<Value, 7> values;
    juce::String message;
    int previewing = -1;
    juce::Rectangle<int> list, status;
    void layoutContent (juce::Rectangle<int>) override;
    void paintContent (juce::Graphics&) override;
    int rowAt (juce::Point<int>) const;
    static constexpr int valueWidth = 100;   // of the list, on the right
    st::FrameClock clock { *this, [this] (double) { refresh(); }, 4.0 };   // (the preview can end elsewhere)
};

} // namespace stmaster
