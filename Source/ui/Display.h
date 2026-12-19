#pragma once
#include "../PluginProcessor.h"
#include "Style.h"

namespace stmaster
{

/** The whole-window display: the input scrolling from right to left on a 0..-48 dB scale, violet below the threshold
    and dark above it, gain reduction hanging from the top in red (orange where it's deep) with the deepest reduction
    of each stretch labelled, and the threshold: a dotted gold line with its readout on the left (drag it, Shift for
    fine, double-click to type, Option-click to reset) and the Delta button (headphones) next to the readout: click to
    hear only what's removed, or press and hold to hear it until you let go (drag while holding to move the threshold).

    Time runs at a fixed speed (pixels per second), so a wider window shows a longer stretch. */
class WaveDisplay : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit WaveDisplay (StMasterProcessor&);
    ~WaveDisplay() override;

    void tick (double dt);
    /** Right edge of the plot (the meter panel sits beyond it, the dB labels just left of it). */
    void setPlotRight (float x) { if (std::abs (x - plotRight) > 0.01f) { plotRight = x; repaint(); } }

    static constexpr float dbRange = 48.0f;
    juce::Rectangle<float> getPlot() const;
    float dbToY (float db) const;

    void paint (juce::Graphics&) override;
    /** What the display shows, for the blurred copy under frosted glass (st::FrostPane::setBehindPainter): same
        coordinates as paint(), no children. Only what the clip region touches is drawn. */
    void paintScene (juce::Graphics&);
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** For tests / snapshots: show the hover state of the threshold readout (with the Delta button). */
    void setHoverReadout (bool b) { hoverReadout = b; hoverFade.snap (b ? 1.0f : 0.0f); repaint(); }

private:
    StMasterProcessor& proc;
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    float plotRight = 800.0f;
    static constexpr float pixelsPerSecond = 190.0f;

    bool hoverLine = false, hoverReadout = false, hoverDelta = false, dragging = false, deltaHeld = false, deltaWasOn = false;
    float dragStartDb = 0.0f, dragStartY = 0.0f;
    double deltaDownMs = 0.0;
    st::Animated hoverFade;
    std::unique_ptr<juce::TextEditor> entry;

    float threshold() const;
    juce::Rectangle<float> readoutBounds() const;
    juce::Rectangle<float> deltaBounds() const;
    bool overLine (juce::Point<float>) const;
    void beginThresholdDrag (float y);
    void setThreshold (float db);
    void endThresholdDrag();
    void showEntry();
};

} // namespace stmaster
