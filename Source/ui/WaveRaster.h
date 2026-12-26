#pragma once
#include "Style.h"

namespace stmaster
{

/** The scrolling levels drawn as fine threads: the input as a grey body from the threshold down with a clear outline and
    five fainter lines nested below it, only a faint outline of it above the threshold, and the gain reduction hanging
    from 0 dB as nested threads with a soft fill and glow (nothing at all where nothing is reduced). Everything fades out
    at the left, at the live (right) edge and towards the bottom.

    It writes the pixels itself, column by column, into one image at the display's resolution: the whole picture is a
    function of x, so some twenty soft lines, fills and fades cost a fraction of what stroking paths would. The grid stands
    still and is a picture of its own; of what scrolls by, only the rows that hold something are written, and only the edges
    are computed pixel by pixel (see render). */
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
    static constexpr float leftFade = 64.0f, rightFade = 29.0f;   // px
    static constexpr float fineLine = 0.8f;

    /** The history as it stands at display position `position` (absolute frame index, see st::SmoothScroll), with
        `framesPerPixel` frames to a px. Cheap: the pixels are only written when it is drawn, and only once. */
    void set (const st::HistoryReader&, double position, double framesPerPixel, const Layout&);

    /** Whether a frame of the history can be seen at all, where the levels have faded out at -rangeDb. */
    static bool shows (const st::LevelHistory::Frame& f, float rangeDb) noexcept { return f.inDb > -rangeDb || f.grDb < -0.005f; }

    /** `owner` = the component being painted (its place on the pixel grid keeps the fine lines sharp). */
    void draw (juce::Graphics&, const juce::Component& owner);
    /** The same picture averaged down to a few px, only where the graphics' clip is: for what is blurred anyway. */
    void drawSoft (juce::Graphics&, const juce::Component& owner);

private:
    const st::HistoryReader* reader = nullptr;
    Layout layout;
    double position = 0.0, framesPerPixel = 1.0;
    bool dirty = true, stillDirty = true;

    // both may be wider than the area: they only grow while the display's width slides
    juce::Image still;                  // the grid
    juce::Image image;                  // what moves: the rows from `imageTop` down to the bottom
    bool empty = true;                  // nothing moves
    int columns = 0, rows = 0;          // the part in use
    int imageTop = 0, roomFor = 0;      // (for how many frames the image has been larger than it needs to be)
    float scale = 0.0f;                 // image px per px
    juce::Point<float> phase;           // where the component starts between two device px
    juce::Point<int> origin;            // device px from the component's corner to the picture's

    struct Point { float in, gain; };
    std::vector<Point> points;          // image px down; `firstPointX` + k * `pointStep` across
    float firstPointX = 0.0f, pointStep = 1.0f;
    // one value per pixel column: y of the lines, how present they are there, and scratch
    std::vector<float> in, kept, gain, levelShow, gainShow, gridShow, softKept, softGain, nested, line, sums;
    std::vector<float> padded, runs;                             // a line with a little more at its ends, and how far it runs up or down
    std::vector<float> moved, covers;                            // one per point; one per row of a steep line
    std::vector<float> rowFade, rowEven;                         // one per pixel row: the levels' fade, and none
    std::vector<char> gridRow;                                   // whether the grid has anything in this row
    std::vector<float> glow, glowScratch, glowRow[2];
    int glowW = 0, glowH = 0;
    float glowCell = 1.0f;
    std::vector<int> glowIndex, strokeFrom, strokeTo;            // the cell left of a pixel column; rows of the glow's line per cell column
    std::vector<float> glowMix;                                  // and how far the column is on the way to the next cell

    /** Some columns side by side, and where down the picture there is something to compute in them. */
    struct Block
    {
        int x = 0, width = 0;
        float bodyFrom = 0.0f, bodySolid = 0.0f;                 // the body begins / is even from here
        float gainTo = 0.0f, gainSolid = 0.0f;                   // the gain reduction's fill ends / is even up to here
        int glowFrom = 0, glowTo = -1;                           // cells
        int glowHeld[2] = { -1, -1 };                            // which rows of cells `glowRow` holds here
    };
    std::vector<Block> blocks;

    void prepare (juce::Graphics&, const juce::Component&);
    bool sample();
    void render();
    void renderStill();
    void renderGlow();
    void findBlocks();
    void fitImage (int firstRow);
    void drawAt (juce::Graphics&, const juce::Image&, int row) const;
    void smooth (const std::vector<float>& source, std::vector<float>& result, int radius);
    /** One of the nested lines: soft shapes, one value a column. */
    void stroke (juce::Image::BitmapData&, const std::vector<float>& y, const std::vector<float>& show, float width, juce::Colour, float alpha);
    /** A line through the points themselves, sharp at every tip and steep edge; each point moved `towards` (0..1) the
        y `leanTo`. Only rows firstRow..lastRow are drawn. */
    void strokePoints (juce::Image::BitmapData&, float Point::* value, float leanTo, float towards, const std::vector<float>& show,
                       float width, juce::Colour, float alpha, float firstRow, float lastRow, bool fadesDown);
    float toImageY (float y) const noexcept { return y * scale + phase.y - (float) origin.y; }
};

} // namespace stmaster
