#pragma once
#include "../PluginProcessor.h"
#include "Style.h"
#include "WaveRaster.h"

namespace stmaster
{

//==============================================================================
/** The whole-window display: the input scrolling from right to left on a 0..-48 dB scale, grey from the threshold down
    and a faint outline above it, gain reduction hanging from 0 dB in purple threads with the deepest reduction of each
    stretch labelled, and the threshold: a warm-white line with its readout on the left (drag it, Shift for fine,
    the wheel, double-click to type, Cmd / Ctrl- or Alt-click to reset, right-click for its menu, all of it anywhere along
    the line) and the Delta button next to the readout: click to hear only what's removed, or press and hold to hear it
    until you let go (drag while holding to move the threshold).

    Time runs at a fixed speed (pixels per second), so a wider window shows a longer stretch. The background is
    transparent, and the levels reach down under the panels that float over the display. */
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
    WaveRaster raster;
    juce::int64 lastShown = -1;                      // the newest frame of the history that can be seen: without any on screen nothing moves
    float plotRight = 800.0f;
    static constexpr float pixelsPerSecond = 190.0f;

    bool hoverLine = false, hoverReadout = false, hoverDelta = false, turnsLine = false, dragging = false, deltaHeld = false, deltaWasOn = false;
    float dragStartDb = 0.0f;
    st::PointerTrail trail;
    st::WheelTurn wheelTurn;
    double deltaDownMs = 0.0;
    st::Animated hoverFade, deltaHoverFade, deltaOnFade;
    float shownThreshold = 0.0f;
    st::ValueEntry valueEntry;
    juce::Component::SafePointer<juce::TextEditor> entry;       // its field, while it is open

    struct Dip { float x, db; };
    std::vector<Dip> dips;                           // the deepest reduction of each stretch on screen
    std::array<double, 3> dipsFor {};                // position, newest frame and width they were looked up for
    std::map<juce::String, float> pillWidths;        // of the numbers seen so far: measuring text is slow
    st::StillPicture<float> stillScale;
    st::StillPicture<std::array<float, 6>> stillThreshold;

    float threshold() const;
    bool deltaOn() const;
    /** The live edge: the newest level; the dB numbers stand between it and the right end of the plot. */
    float liveX() const noexcept { return plotRight - 42.4f; }
    double framesPerPixel() const { return juce::jmax (1.0, reader.getFrameRate()) / pixelsPerSecond; }
    void updateRaster();
    void findDips();
    void repaintPlot();
    void paintScale (juce::Graphics&) const;
    void paintDips (juce::Graphics&);
    float pillWidth (const juce::String&);
    void paintThreshold (juce::Graphics&) const;
    void paintReadout (juce::Graphics&) const;
    juce::Rectangle<int> thresholdArea() const;
    juce::Rectangle<float> readoutBounds() const;
    juce::Rectangle<int> entryBounds() const { return readoutBounds().reduced (8.0f, 2.0f).toNearestInt(); }
    juce::Rectangle<float> deltaBounds() const;
    bool overLine (juce::Point<float>) const;
    bool overDelta (juce::Point<float> p) const { return deltaBounds().expanded (2.0f).contains (p); }
    bool turnedOrOver (const juce::MouseEvent&);
    void setDelta (bool on);
    void letGoOfDelta (bool on);
    void beginThresholdDrag();
    void setThreshold (float db);
    void endThresholdDrag();
    void setThresholdAsStep (float normalised);
    void resetThreshold() { setThresholdAsStep (proc.param (ids::threshold).getDefaultValue()); }
    void showEntry();
    void showThresholdMenu();
    void showDeltaMenu();
};

} // namespace stmaster
