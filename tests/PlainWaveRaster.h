#pragma once
#include "ui/Display.h"

/** The scrolling levels as they were drawn at first: every pixel of the picture computed anew in every frame. WaveRaster takes
    short cuts to the same picture; testPicture compares the two. Not used by the plug-in. */
namespace plain
{

namespace style = stmaster::style;

constexpr float leftFadePx = 64.0f, rightFadePx = 29.0f;
constexpr float fineLine = 0.8f;
constexpr int threadsBelow = 5, gainThreads = 5;

inline float clamp01 (float v) noexcept { return juce::jmin (1.0f, juce::jmax (0.0f, v)); }

/** Where a component's top left falls between two device pixels, at `scale` device pixels to a px of its own. */
inline juce::Point<float> pixelPhase (const juce::Component& c, float scale)
{
    auto* top = c.getTopLevelComponent();
    const float own = juce::Component::getApproximateScaleFactorForComponent (&c);
    if (top == nullptr || own <= 0.0f) return {};
    const auto p = top->getLocalPoint (&c, juce::Point<float>()) * (scale / own);
    auto part = [] (float v) { const float f = std::round ((v - std::floor (v)) * 16.0f) / 16.0f; return f >= 1.0f ? 0.0f : f; };
    return { part (p.x), part (p.y) };
}

/** Colour (0..1) with alpha a over a premultiplied pixel. */
inline void blend (juce::PixelARGB& p, float r, float g, float b, float a) noexcept
{
    const float keep = 1.0f - a;
    auto mix = [keep] (juce::uint8 old, float add) { return (juce::uint8) juce::jmin (255.0f, (float) old * keep + add * 255.0f + 0.5f); };
    p.setARGB (mix (p.getAlpha(), a), mix (p.getRed(), r * a), mix (p.getGreen(), g * a), mix (p.getBlue(), b * a));
}

class PlainWaveRaster
{
public:
    using Layout = stmaster::WaveRaster::Layout;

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

inline void PlainWaveRaster::set (const st::HistoryReader& r, double pos, double fpp, const Layout& l)
{
    if (reader == &r && juce::exactlyEqual (pos, position) && juce::exactlyEqual (fpp, framesPerPixel) && l == layout) return;
    reader = &r;
    position = pos;
    framesPerPixel = fpp;
    layout = l;
    dirty = true;
}

inline void PlainWaveRaster::prepare (juce::Graphics& g, const juce::Component& owner)
{
    const float wanted = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto where = pixelPhase (owner, wanted);
    const auto device = (layout.area * wanted + where).getSmallestIntegerContainer();
    const int w = juce::jmax (1, device.getWidth()), h = juce::jmax (1, device.getHeight());
    if (image.isNull() || ! juce::exactlyEqual (wanted, scale) || where != phase || device.getPosition() != origin || w != columns || h != image.getHeight())
    {
        scale = wanted;
        phase = where;
        origin = device.getPosition();
        columns = w;
        if (image.isNull() || image.getHeight() != h || image.getWidth() < w) image = juce::Image (juce::Image::ARGB, w, h, false);
        for (auto* v : { &in, &kept, &gain, &levelShow, &gainShow, &gridShow, &softKept, &softGain, &nested, &line, &glowRow[0], &glowRow[1] })
            v->assign ((size_t) w, 0.0f);
        glowCell = 2.4f * scale;   // blurred by two boxes of five of these: a soft glow of about 5 px
        glowW = (int) std::ceil ((float) w / glowCell) + 1;
        dirty = true;
    }
    if (dirty) render();
    dirty = false;
}

inline void PlainWaveRaster::draw (juce::Graphics& g, const juce::Component& owner)
{
    if (reader == nullptr || layout.area.isEmpty()) return;
    prepare (g, owner);
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::translation ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
    if (image.getWidth() > columns) g.reduceClipRegion (0, 0, columns, image.getHeight());
    g.setOpacity (1.0f);
    g.drawImageAt (image, 0, 0);
}

inline void PlainWaveRaster::drawSoft (juce::Graphics& g, const juce::Component& owner)
{
    if (reader == nullptr || layout.area.isEmpty()) return;
    prepare (g, owner);

    // blocks of about 4 px, only those in the clip
    const int f = juce::jmax (2, juce::roundToInt (4.0f * scale));
    const auto clip = (g.getClipBounds().toFloat() * scale + phase).getSmallestIntegerContainer().translated (-origin.x, -origin.y);
    const int bx0 = juce::jmax (0, clip.getX() / f - 1), by0 = juce::jmax (0, clip.getY() / f - 1);
    const int bx1 = juce::jmin (columns / f, clip.getRight() / f + 2), by1 = juce::jmin (image.getHeight() / f, clip.getBottom() / f + 2);
    if (bx1 <= bx0 || by1 <= by0) return;

    juce::Image small (juce::Image::ARGB, bx1 - bx0, by1 - by0, false, juce::SoftwareImageType());
    {
        const juce::Image::BitmapData src (image, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dst (small, juce::Image::BitmapData::writeOnly);
        std::vector<juce::uint32> blocks ((size_t) (bx1 - bx0) * 4);
        const auto area = (juce::uint32) (f * f);
        for (int by = by0; by < by1; ++by)
        {
            std::fill (blocks.begin(), blocks.end(), 0u);
            for (int y = by * f; y < (by + 1) * f; ++y)
            {
                const auto* p = src.getPixelPointer (bx0 * f, y);
                for (auto* s = blocks.data(); s != blocks.data() + blocks.size(); s += 4)
                    for (int i = 0; i < f; ++i, p += 4)
                        for (int c = 0; c < 4; ++c) s[c] += p[c];
            }
            auto* d = dst.getLinePointer (by - by0);
            for (size_t i = 0; i < blocks.size(); ++i) d[i] = (juce::uint8) (blocks[i] / area);
        }
    }
    g.setOpacity (1.0f);
    g.drawImageTransformed (small, juce::AffineTransform::translation ((float) bx0, (float) by0).scaled ((float) f)
                                       .translated ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
}

inline bool PlainWaveRaster::sample()
{
    const auto& a = layout.area;
    const float lowest = (layout.fadeTo + 4.0f - layout.zeroY) / layout.pxPerDb;   // below the fade, so silence shows nothing
    points.clear();

    // whole frames to a point (about 1.5 px), and points at multiples of that (absolute index): nothing shimmers as it scrolls
    const int64_t per = juce::jmax ((int64_t) 1, (int64_t) std::llround (framesPerPixel * 1.5));
    const int64_t newest = juce::jmin ((int64_t) reader->end() - 1, (int64_t) std::floor (position));
    const int64_t oldest = (int64_t) std::floor (position - (double) a.getWidth() * framesPerPixel);
    const int64_t b1 = newest / per;
    const int64_t b0 = juce::jmax (((int64_t) reader->begin() + per - 1) / per, juce::jmax ((int64_t) 0, oldest) / per - 2);
    if (reader->size() >= 2 && newest >= (int64_t) reader->begin())
        for (int64_t b = b0; b <= b1; ++b)
        {
            float inDb = -120.0f, grDb = 0.0f;
            for (int64_t f = b * per; f < (b + 1) * per && f <= newest; ++f)
            {
                const auto& x = reader->at ((uint32_t) f);
                inDb = juce::jmax (inDb, x.inDb);
                grDb = juce::jmin (grDb, x.grDb);
            }
            auto yOf = [&] (float down) { return toImageY (layout.zeroY + down * layout.pxPerDb); };
            points.push_back ({ yOf (juce::jlimit (0.0f, lowest, -inDb)), yOf (juce::jlimit (0.0f, lowest, -grDb)) });
        }
    const size_t n = points.size();
    const bool any = n >= 2;

    const float right = a.getRight(), pxPerPoint = (float) ((double) per / framesPerPixel);
    firstPointX = (float) ((double) right - (position - ((double) b0 + 0.5) * (double) per) / framesPerPixel) * scale + phase.x - (float) origin.x;
    pointStep = pxPerPoint * scale;
    const float none = toImageY (layout.zeroY + lowest * layout.pxPerDb), zero = toImageY (layout.zeroY), th = toImageY (layout.thresholdY);
    for (size_t i = 0; i < (size_t) columns; ++i)
    {
        const float px = ((float) (origin.x + (int) i) + 0.5f - phase.x) / scale;
        gridShow[i] = juce::jmin (clamp01 ((px - a.getX()) / leftFadePx), clamp01 ((right - px) / rightFadePx));
        if (! any)
        {
            in[i] = none;
            gain[i] = zero;
            levelShow[i] = 0.0f;
            continue;
        }
        const double frame = position - (double) (right - px) * framesPerPixel;
        const float u = (float) (frame / (double) per - 0.5 - (double) b0);
        const float c = juce::jlimit (0.0f, (float) (n - 1), u);
        const size_t k = juce::jmin ((size_t) c, n - 2);
        const float s = c - (float) k;
        in[i] = points[k].in + (points[k + 1].in - points[k].in) * s;
        gain[i] = points[k].gain + (points[k + 1].gain - points[k].gain) * s;
        levelShow[i] = gridShow[i] * clamp01 (u * pxPerPoint / 30.0f);   // eases in where a fresh history starts
    }

    // each column shows the stretch of the line halfway to its neighbours: centre it on that, so steep edges end where they should
    for (auto* v : { &in, &gain })
    {
        float before = v->front();
        for (size_t i = 0; i < v->size(); ++i)
        {
            const float here = (*v)[i], after = (*v)[juce::jmin (i + 1, v->size() - 1)];
            (*v)[i] = 0.25f * (before + after) + 0.5f * here;
            before = here;
        }
    }

    auto ease = [] (float v) { const float c = clamp01 (v); return c * c * (3.0f - 2.0f * c); };
    for (size_t i = 0; i < (size_t) columns; ++i)
    {
        kept[i] = juce::jmax (in[i], th);
        gainShow[i] = levelShow[i] * ease ((gain[i] - zero) / (1.6f * scale));    // no reduction: no line along 0 dB
    }
    return any;
}

inline float PlainWaveRaster::levelFade (float imageY) const noexcept
{
    const float y = (imageY - phase.y + (float) origin.y) / scale;
    return clamp01 ((layout.fadeTo - y) / (layout.fadeTo - layout.fadeFrom));
}

inline void PlainWaveRaster::smooth (const std::vector<float>& source, std::vector<float>& result, int radius)
{
    // two running averages: the small teeth go, the shape stays
    const int n = (int) source.size();
    result = source;
    sums.resize ((size_t) n + 1);
    for (int pass = 0; pass < 2; ++pass)
    {
        sums[0] = 0.0f;
        for (int i = 0; i < n; ++i) sums[(size_t) i + 1] = sums[(size_t) i] + (result[(size_t) i] - result[0]);   // relative: stays exact
        const float base = result[0];
        for (int i = 0; i < n; ++i)
        {
            const int from = juce::jmax (0, i - radius), to = juce::jmin (n, i + radius + 1);
            result[(size_t) i] = base + (sums[(size_t) to] - sums[(size_t) from]) / (float) (to - from);
        }
    }
}

inline void PlainWaveRaster::renderGlow()
{
    const float deepest = *std::max_element (gain.begin(), gain.end());
    glowH = juce::jlimit (1, (int) std::ceil ((float) image.getHeight() / glowCell) + 1, (int) std::ceil (deepest / glowCell) + 7);
    const auto cells = (size_t) glowW * (size_t) glowH;
    glow.assign (cells, 0.0f);
    glowScratch.resize (cells);

    // a wide stroke (two cells) along the line at low resolution: every pixel column adds its piece of it, so it glides
    // as it scrolls ...
    const float toCell = 1.0f / glowCell;
    for (int x = 0; x < columns; ++x)
    {
        const auto i = (size_t) x;
        if (gainShow[i] <= 0.0f) continue;
        const float rise = 0.5f * std::abs (gain[(size_t) juce::jmin (columns - 1, x + 1)] - gain[(size_t) juce::jmax (0, x - 1)]);
        const float lo = (gain[i] - 0.5f * rise) * toCell - 1.0f, hi = (gain[i] + 0.5f * rise) * toCell + 1.0f;
        const int c = juce::jmin (glowW - 1, (int) ((float) x * toCell));
        const float density = 0.4f * gainShow[i] * 2.0f * std::sqrt (1.0f + rise * rise) * toCell / (hi - lo);
        for (int row = juce::jmax (0, (int) lo); row <= juce::jmin (glowH - 1, (int) hi); ++row)
            glow[(size_t) row * (size_t) glowW + (size_t) c] += density * clamp01 (juce::jmin ((float) row + 1.0f, hi) - juce::jmax ((float) row, lo));
    }
    for (auto& v : glow) v = juce::jmin (v, 0.5f);

    // ... blurred with two boxes of five cells
    constexpr int r = 2;
    constexpr float share = 1.0f / (float) (2 * r + 1);
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int y = 0; y < glowH; ++y)
        {
            const float* s = &glow[(size_t) y * (size_t) glowW];
            float* d = &glowScratch[(size_t) y * (size_t) glowW];
            for (int x = 0; x < glowW; ++x)
            {
                float sum = 0.0f;
                for (int k = -r; k <= r; ++k) sum += s[juce::jlimit (0, glowW - 1, x + k)];
                d[x] = sum * share;
            }
        }
        std::fill (glow.begin(), glow.end(), 0.0f);
        for (int y = 0; y < glowH; ++y)
            for (int k = juce::jmax (0, y - r); k <= juce::jmin (glowH - 1, y + r); ++k)
            {
                const float* s = &glowScratch[(size_t) k * (size_t) glowW];
                float* d = &glow[(size_t) y * (size_t) glowW];
                for (int x = 0; x < glowW; ++x) d[x] += s[x] * share;
            }
    }
}

inline void PlainWaveRaster::stroke (juce::Image::BitmapData& bd, const std::vector<float>& y, const std::vector<float>& show, float width,
                         juce::Colour colour, float alpha) const
{
    const int w = columns, h = bd.height;
    const float half = 0.5f * width * scale, full = juce::jmin (1.0f, 2.0f * half), beside = clamp01 (half - 0.5f);
    const float r = colour.getFloatRed(), g = colour.getFloatGreen(), b = colour.getFloatBlue();
    auto at = [&] (int x) { return y[(size_t) juce::jlimit (0, w - 1, x)]; };

    // how far the line runs up or down within a column
    struct Span
    {
        float centre, reach, weight;   // weight: 0 = level, 1 = steep
        float cover (float yy) const noexcept { return weight * clamp01 (reach + 0.5f - std::abs (yy - centre)); }
    };
    auto span = [&] (int x)
    {
        const float run = 0.5f * std::abs (at (x + 1) - at (x - 1));
        return Span { at (x), 0.5f * run, clamp01 (0.5f * run - 0.5f) };
    };

    Span left = span (0), here = left;
    for (int x = 0; x < w; ++x)
    {
        const auto right = span (x + 1);
        const float a = alpha * show[(size_t) x];
        if (a >= 0.003f)
        {
            const float yc = here.centre, stretch = std::sqrt (1.0f + 4.0f * here.reach * here.reach);
            const float reach = juce::jmin ((half + 0.5f) * stretch, half + 0.5f + here.reach);
            float top = yc - reach, bottom = yc + reach;
            // a steep stretch in the next column is wider than that column: it covers part of this one
            const bool steep = beside > 0.0f && (left.weight > 0.0f || right.weight > 0.0f);
            if (steep)
                for (const auto& n : { left, right })
                    if (n.weight > 0.0f) { top = juce::jmin (top, n.centre - n.reach - 0.5f); bottom = juce::jmax (bottom, n.centre + n.reach + 0.5f); }

            const int y0 = juce::jmax (0, (int) std::floor (top - 0.5f)), y1 = juce::jmin (h - 1, (int) std::ceil (bottom - 0.5f));
            for (int row = y0; row <= y1; ++row)
            {
                const float yy = (float) row + 0.5f, off = std::abs (yy - yc);
                float cover = juce::jmin (full, half + 0.5f - off / stretch, reach - off);
                if (steep) cover = juce::jmax (cover, beside * juce::jmax (left.cover (yy), right.cover (yy)));
                cover *= levelFade (yy);
                if (cover > 0.0f) blend (*reinterpret_cast<juce::PixelARGB*> (bd.getPixelPointer (x, row)), r, g, b, a * cover);
            }
        }
        left = here;
        here = right;
    }
}

inline void PlainWaveRaster::strokePoints (juce::Image::BitmapData& bd, float Point::* value, float from, float towards, const std::vector<float>& show,
                               float width, juce::Colour colour, float alpha, float firstRow, float lastRow, bool fadesDown) const
{
    const float half = 0.5f * width * scale, reach = half + 0.5f, full = juce::jmin (1.0f, 2.0f * half);
    const float r = colour.getFloatRed(), g = colour.getFloatGreen(), b = colour.getFloatBlue();
    const int lastPiece = (int) points.size() - 2;
    const int rowMin = juce::jmax (0, (int) std::floor (firstRow)), rowMax = juce::jmin (bd.height - 1, (int) std::ceil (lastRow) - 1);
    auto yAt = [&] (int k) { return points[(size_t) k].*value + (from - points[(size_t) k].*value) * towards; };

    struct Piece { float x, y, ey, perLength; };   // from (x, y) relative to the column's middle, pointStep across and ey down
    std::array<Piece, 8> pieces;
    for (int x = 0; x < columns; ++x)
    {
        const float a = alpha * show[(size_t) x], xc = (float) x + 0.5f;
        if (a < 0.003f) continue;
        const int k0 = juce::jmax (0, (int) std::floor ((xc - reach - firstPointX) / pointStep));
        const int k1 = juce::jmin (lastPiece, (int) std::floor ((xc + reach - firstPointX) / pointStep));
        size_t n = 0;
        float top = 1.0e9f, bottom = -1.0e9f;
        for (int k = k0; k <= k1 && n < pieces.size(); ++k)
        {
            const float x0 = firstPointX + (float) k * pointStep - xc, y0 = yAt (k), ey = yAt (k + 1) - y0;
            pieces[n++] = { x0, y0, ey, 1.0f / (pointStep * pointStep + ey * ey) };
            const float s0 = clamp01 ((-reach - x0) / pointStep), s1 = clamp01 ((reach - x0) / pointStep);   // the stretch near this column
            top = juce::jmin (top, y0 + ey * s0, y0 + ey * s1);
            bottom = juce::jmax (bottom, y0 + ey * s0, y0 + ey * s1);
        }
        for (int row = juce::jmax (rowMin, (int) std::floor (top - reach)); row <= juce::jmin (rowMax, (int) std::ceil (bottom + reach)); ++row)
        {
            const float yy = (float) row + 0.5f;
            float nearest = 1.0e9f;
            for (size_t i = 0; i < n; ++i)
            {
                const auto& p = pieces[i];
                const float along = clamp01 (((yy - p.y) * p.ey - p.x * pointStep) * p.perLength);
                nearest = juce::jmin (nearest, juce::square (p.x + along * pointStep) + juce::square (p.y + along * p.ey - yy));
            }
            if (nearest >= reach * reach) continue;
            const float cover = juce::jmin (full, reach - std::sqrt (nearest)) * (fadesDown ? levelFade (yy) : 1.0f);
            blend (*reinterpret_cast<juce::PixelARGB*> (bd.getPixelPointer (x, row)), r, g, b, a * cover);
        }
    }
}

inline void PlainWaveRaster::render()
{
    const int w = columns, h = image.getHeight();
    const bool any = sample();
    const float zero = toImageY (layout.zeroY), th = toImageY (layout.thresholdY), floorY = toImageY (layout.floorY);

    // a steep edge crosses several rows within one column: spread it over as many
    auto softness = [w] (const std::vector<float>& y, std::vector<float>& s)
    {
        for (int x = 0; x < w; ++x)
            s[(size_t) x] = 1.0f / juce::jmax (1.0f, 0.5f * std::abs (y[(size_t) juce::jmin (w - 1, x + 1)] - y[(size_t) juce::jmax (0, x - 1)]));
    };
    softness (kept, softKept);
    softness (gain, softGain);
    glowH = 0;
    if (any) renderGlow();
    const int glowEnd = juce::jmin (h, (int) ((float) glowH * glowCell));

    juce::Image::BitmapData bd (image, 0, 0, w, h, juce::Image::BitmapData::writeOnly);
    const auto body = style::waveBottom(), purple = style::grColour();
    const float br = body.getFloatRed(), bg = body.getFloatGreen(), bb = body.getFloatBlue();
    const float pr = purple.getFloatRed(), pg = purple.getFloatGreen(), pb = purple.getFloatBlue();
    const float gainDepth = 7.0f * layout.pxPerDb * scale, gridHalf = 0.5f * fineLine * scale;
    int rowHeld[2] = { -1, -1 };

    // one glow row stretched to the full width
    auto stretchRow = [&] (int slot, int row)
    {
        if (rowHeld[slot] == row) return;
        rowHeld[slot] = row;
        const float* s = &glow[(size_t) juce::jlimit (0, glowH - 1, row) * (size_t) glowW];
        float* d = glowRow[slot].data();
        const float step = 1.0f / glowCell;
        for (int x = 0; x < w; ++x)
        {
            const float c = juce::jmax (0.0f, ((float) x + 0.5f) * step - 0.5f);
            const int i = juce::jmin (glowW - 2, (int) c);
            d[x] = s[i] + (s[i + 1] - s[i]) * (c - (float) i);
        }
    };
    auto pack = [] (float a, float r, float g, float b)   // premultiplied 0xAARRGGBB, JUCE's layout on macOS and Windows
    {
        return ((juce::uint32) (int) (a * 255.0f + 0.5f) << 24) | ((juce::uint32) (int) (r * 255.0f + 0.5f) << 16)
             | ((juce::uint32) (int) (g * 255.0f + 0.5f) << 8) | (juce::uint32) (int) (b * 255.0f + 0.5f);
    };

    for (int y = 0; y < h; ++y)
    {
        const float yy = (float) y + 0.5f;
        float grid = 0.0f;
        for (float db = 0.0f; db < 47.0f; db += 6.0f)
            grid = juce::jmax (grid, (db > 0.0f ? 0.035f : 0.12f) * clamp01 (gridHalf + 0.5f - std::abs (yy - toImageY (layout.zeroY + db * layout.pxPerDb))));

        auto* px = reinterpret_cast<juce::uint32*> (bd.getLinePointer (y));
        const float *pk = kept.data(), *sk = softKept.data(), *show = levelShow.data(), *gs = gridShow.data();
        const bool bodyHere = yy > th - 1.0f;
        const float bodyAlpha = levelFade (yy) * juce::jmap (clamp01 ((yy - th) / (floorY - th)), 0.5f, 0.07f);
        if (y >= glowEnd)
        {
            if (bodyHere)
                for (int x = 0; x < w; ++x)
                {
                    const float c = clamp01 ((yy - pk[x]) * sk[x] + 0.5f) * bodyAlpha * show[x], l = grid * gs[x] * (1.0f - c);
                    px[x] = pack (l + c, l + br * c, l + bg * c, l + bb * c);
                }
            else if (grid > 0.0f)
                for (int x = 0; x < w; ++x) { const float l = grid * gs[x]; px[x] = pack (l, l, l, l); }
            else
                std::fill (px, px + w, 0u);
            continue;
        }

        const float gainAlpha = juce::jmap (clamp01 ((yy - zero) / gainDepth), 0.22f, 0.6f) * clamp01 (yy - zero + 0.5f);
        const float row = juce::jmax (0.0f, yy / glowCell - 0.5f), mix = row - std::floor (row);
        const int r0 = (int) row;
        stretchRow (r0 & 1, r0);
        stretchRow ((r0 + 1) & 1, r0 + 1);
        const float *g0 = glowRow[r0 & 1].data(), *g1 = glowRow[(r0 + 1) & 1].data(), *pga = gain.data(), *sga = softGain.data(), *gain0 = gainShow.data();
        for (int x = 0; x < w; ++x)
        {
            const float c = clamp01 ((yy - pk[x]) * sk[x] + 0.5f) * bodyAlpha * show[x], l = grid * gs[x] * (1.0f - c);
            const float fill = clamp01 ((pga[x] - yy) * sga[x] + 0.5f) * gainAlpha * gain0[x], shine = clamp01 (g0[x] + (g1[x] - g0[x]) * mix);
            const float p = fill + shine - fill * shine, k = 1.0f - p;
            px[x] = pack ((l + c) * k + p, (l + br * c) * k + pr * p, (l + bg * c) * k + pg * p, (l + bb * c) * k + pb * p);
        }
    }
    if (! any) return;

    // the outline: faint above the threshold, clear below it
    strokePoints (bd, &Point::in, 0.0f, 0.0f, levelShow, 1.1f * fineLine, juce::Colours::white, 0.34f, 0.0f, th, true);
    strokePoints (bd, &Point::in, 0.0f, 0.0f, levelShow, 1.5f * fineLine, style::waveTop(), 0.7f, th, (float) h, true);

    static constexpr float below[] = { 0.24f, 0.18f, 0.13f, 0.09f, 0.05f };
    smooth (kept, nested, juce::roundToInt (1.6f * scale));
    for (int k = 1; k <= threadsBelow; ++k)
    {
        for (size_t x = 0; x < line.size(); ++x) line[x] = nested[x] + (floorY - nested[x]) * 0.085f * (float) k;
        stroke (bd, line, levelShow, fineLine, style::waveTop(), below[k - 1]);
    }

    for (int k = gainThreads; k >= 0; --k)
        strokePoints (bd, &Point::gain, zero, (float) k / (float) (gainThreads + 1), gainShow, (k > 0 ? 1.0f : 1.6f) * fineLine, purple,
                      k > 0 ? 0.5f - 0.07f * (float) k : 1.0f, zero - 0.5f * scale, (float) h, false);
}

} // namespace plain
