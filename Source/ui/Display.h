#pragma once
#include "../PluginProcessor.h"
#include "Style.h"

namespace stmaster
{

/** The scrolling levels drawn as fine threads: the input as a grey body from the threshold down with a clear outline and
    five fainter lines nested below it, only a faint outline of it above the threshold, and the gain reduction hanging
    from 0 dB as nested threads with a soft fill and glow (nothing at all where nothing is reduced). Everything fades out
    at the left, at the live (right) edge and towards the bottom.

    It writes the pixels itself, column by column, into one image at the display's resolution: the whole picture is a
    function of x, so some twenty soft lines, fills and fades cost a fraction of what stroking paths would. */
class WaveRaster
{
public:
    /** Where things go, in the coordinates of the component that draws it. */
    struct Layout
    {
        juce::Rectangle<float> area;                  // what the image covers; newest at its right edge
        float zeroY = 0.0f, pxPerDb = 1.0f;           // y of 0 dB; px down per dB
        float thresholdY = 0.0f;
        float floorY = 0.0f;                          // the body thins out and the nested lines lean towards this y
        float fadeFrom = 0.0f, fadeTo = 1.0f;         // the levels fade out between these two y

        bool operator== (const Layout&) const noexcept;
    };

    /** The history as it stands at display position `position` (absolute frame index, see st::SmoothScroll), with
        `framesPerPixel` frames to a px. Cheap: the pixels are only written when it is drawn, and only once. */
    void set (const st::HistoryReader&, double position, double framesPerPixel, const Layout&);

    /** `owner` = the component being painted (its place on the pixel grid keeps the fine lines sharp). */
    void draw (juce::Graphics&, const juce::Component& owner);
    /** The same picture averaged down to a few px, only where the graphics' clip is: for what is blurred anyway. */
    void drawSoft (juce::Graphics&, const juce::Component& owner);

private:
    const st::HistoryReader* reader = nullptr;
    Layout layout;
    double position = 0.0, framesPerPixel = 1.0;
    bool dirty = true;

    juce::Image image;                  // may be wider than the area: it only grows while the display's width slides
    int columns = 0;                    // the part of it in use
    float scale = 0.0f;                 // image px per px
    juce::Point<float> phase;           // where the component starts between two device px
    juce::Point<int> origin;            // device px from the component's corner to the image's

    struct Point { float in, gain; };
    std::vector<Point> points;          // image px down; `firstPointX` + k * `pointStep` across
    float firstPointX = 0.0f, pointStep = 1.0f;
    // one value per pixel column: y of the lines, how present they are there, and scratch
    std::vector<float> in, kept, gain, levelShow, gainShow, gridShow, softKept, softGain, nested, line, sums;
    std::vector<float> glow, glowScratch, glowRow[2];
    int glowW = 0, glowH = 0;
    float glowCell = 1.0f;

    void prepare (juce::Graphics&, const juce::Component&);
    bool sample();
    void render();
    void renderGlow();
    void smooth (const std::vector<float>& source, std::vector<float>& result, int radius);
    /** One of the nested lines: soft shapes, one value a column. */
    void stroke (juce::Image::BitmapData&, const std::vector<float>& y, const std::vector<float>& show, float width, juce::Colour, float alpha) const;
    /** A line through the points themselves, sharp at every tip and steep edge; each point moved `towards` (0..1) the
        y `from`. Only rows firstRow..lastRow are drawn. */
    void strokePoints (juce::Image::BitmapData&, float Point::* value, float from, float towards, const std::vector<float>& show,
                       float width, juce::Colour, float alpha, float firstRow, float lastRow, bool fadesDown) const;
    float toImageY (float y) const noexcept { return y * scale + phase.y - (float) origin.y; }
    float levelFade (float imageY) const noexcept;
};

//==============================================================================
/** The whole-window display: the input scrolling from right to left on a 0..-48 dB scale, grey from the threshold down
    and a faint outline above it, gain reduction hanging from 0 dB in purple threads with the deepest reduction of each
    stretch labelled, and the threshold: a warm-white line with its readout on the left (drag it, Shift for fine,
    double-click to type, Cmd / Ctrl-click to reset) and the Delta button (headphones) next to the readout: click to hear
    only what's removed, or press and hold to hear it until you let go (drag while holding to move the threshold).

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
    float plotRight = 800.0f;
    static constexpr float pixelsPerSecond = 190.0f;

    bool hoverLine = false, hoverReadout = false, hoverDelta = false, dragging = false, deltaHeld = false, deltaWasOn = false;
    float dragStartDb = 0.0f, dragStartY = 0.0f;
    double deltaDownMs = 0.0;
    st::Animated hoverFade, deltaHoverFade, deltaOnFade;
    float shownThreshold = 0.0f;
    std::unique_ptr<juce::TextEditor> entry;

    struct Dip { float x, db; };
    std::vector<Dip> dips;                           // the deepest reduction of each stretch on screen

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
    void paintThreshold (juce::Graphics&);
    void paintReadout (juce::Graphics&);
    juce::Rectangle<float> readoutBounds() const;
    juce::Rectangle<int> entryBounds() const { return readoutBounds().reduced (8.0f, 2.0f).toNearestInt(); }
    juce::Rectangle<float> deltaBounds() const;
    bool overLine (juce::Point<float>) const;
    void beginThresholdDrag (float y);
    void setThreshold (float db);
    void endThresholdDrag();
    void showEntry();
};

} // namespace stmaster
