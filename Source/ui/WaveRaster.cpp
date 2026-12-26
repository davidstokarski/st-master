#include "WaveRaster.h"

namespace stmaster
{

namespace
{
    constexpr int threadsBelow = 5, gainThreads = 5;             // nested lines besides the main one
    constexpr int blockWidth = 32;                               // px
    constexpr int side = 16;                                     // columns a line is drawn in at a time
    constexpr float columnCost = 14.0f;                          // what starting on a single column costs, in pixels
    constexpr float visible = 0.768f;                            // of 256: lines fainter than this are left out

    float clamp01 (float v) noexcept { return juce::jmin (1.0f, juce::jmax (0.0f, v)); }

    /** Where a component's top left falls between two device pixels, at `scale` device pixels to a px of its own. */
    juce::Point<float> pixelPhase (const juce::Component& c, float scale)
    {
        auto* top = c.getTopLevelComponent();
        const float own = juce::Component::getApproximateScaleFactorForComponent (&c);
        if (top == nullptr || own <= 0.0f) return {};
        const auto p = top->getLocalPoint (&c, juce::Point<float>()) * (scale / own);
        auto part = [] (float v) { const float f = std::round ((v - std::floor (v)) * 16.0f) / 16.0f; return f >= 1.0f ? 0.0f : f; };
        return { part (p.x), part (p.y) };
    }

    /** An opaque colour laid over a premultiplied pixel with opacity `a` (0..256); two channels at a time. */
    inline void blend (juce::uint32& p, juce::uint32 colour, juce::uint32 a) noexcept
    {
        constexpr juce::uint32 odd = 0x00ff00ffu, half = 0x00800080u;
        const juce::uint32 keep = 256u - a;
        p = ((((colour & odd) * a + (p & odd) * keep + half) >> 8) & odd)
          | (((((colour >> 8) & odd) * a + ((p >> 8) & odd) * keep + half)) & ~odd);
    }

    /** Premultiplied 0xAARRGGBB, JUCE's layout on macOS and Windows. */
    inline juce::uint32 pack (float a, float r, float g, float b) noexcept
    {
        return ((juce::uint32) (int) (a * 255.0f + 0.5f) << 24) | ((juce::uint32) (int) (r * 255.0f + 0.5f) << 16)
             | ((juce::uint32) (int) (g * 255.0f + 0.5f) << 8) | (juce::uint32) (int) (b * 255.0f + 0.5f);
    }

    /** Rounds down, to a thousandth, also a little below 0; unlike std::floor in a loop that works on several values at once everywhere. */
    inline int rowOf (float y) noexcept { return (int) (y + 4096.0f) - 4096; }

    inline float squared (float v) noexcept { return v * v; }
}

//==============================================================================
bool WaveRaster::Layout::operator== (const Layout& o) const noexcept
{
    auto same = [] (float a, float b) { return juce::exactlyEqual (a, b); };
    return area == o.area && same (zeroY, o.zeroY) && same (pxPerDb, o.pxPerDb) && same (thresholdY, o.thresholdY)
        && same (floorY, o.floorY) && same (fadeFrom, o.fadeFrom) && same (fadeTo, o.fadeTo);
}

void WaveRaster::set (const st::HistoryReader& r, double pos, double fpp, const Layout& l)
{
    if (reader == &r && juce::exactlyEqual (pos, position) && juce::exactlyEqual (fpp, framesPerPixel) && l == layout) return;
    auto standing = layout;                    // the grid does not depend on the threshold
    standing.thresholdY = l.thresholdY;
    stillDirty |= ! (standing == l);
    reader = &r;
    position = pos;
    framesPerPixel = fpp;
    layout = l;
    dirty = true;
}

void WaveRaster::prepare (juce::Graphics& g, const juce::Component& owner)
{
    const float wanted = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto where = pixelPhase (owner, wanted);
    const auto device = (layout.area * wanted + where).getSmallestIntegerContainer();
    const int w = juce::jmax (1, device.getWidth()), h = juce::jmax (1, device.getHeight());
    if (columns == 0 || ! juce::exactlyEqual (wanted, scale) || where != phase || device.getPosition() != origin || w != columns || h != rows)
    {
        scale = wanted;
        phase = where;
        origin = device.getPosition();
        if (h != rows) still = image = {};
        columns = w;
        rows = h;
        const auto across = (size_t) w, down = (size_t) h;
        for (auto* v : { &in, &kept, &gain, &levelShow, &gainShow, &gridShow, &softKept, &softGain, &nested, &line, &glowRow[0], &glowRow[1], &glowMix })
            v->assign (across, 0.0f);
        for (auto* v : { &padded, &runs }) v->assign (across + 2 * side, 0.0f);
        for (auto* v : { &rowFade, &covers }) v->assign (down, 0.0f);
        rowEven.assign (down, 1.0f);
        gridRow.assign (down, 0);

        glowCell = 2.4f * scale;   // blurred by two boxes of five of these: a soft glow of about 5 px
        glowW = (int) std::ceil ((float) w / glowCell) + 1;
        glowIndex.assign (across, 0);
        const float step = 1.0f / glowCell;
        for (size_t x = 0; x < across; ++x)
        {
            const float c = juce::jmax (0.0f, ((float) x + 0.5f) * step - 0.5f);
            glowIndex[x] = juce::jmin (glowW - 2, (int) c);
            glowMix[x] = c - (float) glowIndex[x];
        }
        blocks.assign ((size_t) ((columns + blockWidth - 1) / blockWidth), {});
        for (size_t b = 0; b < blocks.size(); ++b)
        {
            blocks[b].x = (int) b * blockWidth;
            blocks[b].width = juce::jmin (blockWidth, columns - blocks[b].x);
        }
        dirty = stillDirty = true;
    }
    if (stillDirty) renderStill();
    if (dirty) render();
    dirty = stillDirty = false;
}

void WaveRaster::drawAt (juce::Graphics& g, const juce::Image& picture, int row) const
{
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::translation ((float) origin.x - phase.x, (float) (origin.y + row) - phase.y).scaled (1.0f / scale));
    if (picture.getWidth() > columns) g.reduceClipRegion (0, 0, columns, picture.getHeight());
    g.setOpacity (1.0f);
    g.drawImageAt (picture, 0, 0);
}

void WaveRaster::draw (juce::Graphics& g, const juce::Component& owner)
{
    if (reader == nullptr || layout.area.isEmpty()) return;
    prepare (g, owner);
    drawAt (g, still, 0);
    if (! empty) drawAt (g, image, imageTop);
}

void WaveRaster::drawSoft (juce::Graphics& g, const juce::Component& owner)
{
    if (reader == nullptr || layout.area.isEmpty()) return;
    prepare (g, owner);

    // blocks of about 4 px, only those in the clip
    const int f = juce::jmax (2, juce::roundToInt (4.0f * scale));
    const auto clip = (g.getClipBounds().toFloat() * scale + phase).getSmallestIntegerContainer().translated (-origin.x, -origin.y);
    const int bx0 = juce::jmax (0, clip.getX() / f - 1), by0 = juce::jmax (0, clip.getY() / f - 1);
    const int bx1 = juce::jmin (columns / f, clip.getRight() / f + 2), by1 = juce::jmin (rows / f, clip.getBottom() / f + 2);
    if (bx1 <= bx0 || by1 <= by0) return;

    juce::Image small (juce::Image::ARGB, bx1 - bx0, by1 - by0, false, juce::SoftwareImageType());
    {
        const juce::Image::BitmapData grid (still, juce::Image::BitmapData::readOnly);
        std::optional<juce::Image::BitmapData> moving;
        if (! empty) moving.emplace (image, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dst (small, juce::Image::BitmapData::writeOnly);
        const int values = (bx1 - bx0) * f * 4;
        std::vector<juce::uint16> down ((size_t) values);        // the rows of a block added up, value by value
        const auto area = (juce::uint32) (f * f);
        for (int by = by0; by < by1; ++by)
        {
            std::fill (down.begin(), down.end(), (juce::uint16) 0);
            auto* sum = down.data();
            for (int y = by * f; y < (by + 1) * f; ++y)
            {
                const auto* over = moving && y >= imageTop ? moving->getPixelPointer (bx0 * f, y - imageTop) : nullptr;
                const auto* under = gridRow[(size_t) y] != 0 ? grid.getPixelPointer (bx0 * f, y) : nullptr;
                if (over != nullptr) for (int i = 0; i < values; ++i) sum[i] = (juce::uint16) (sum[i] + over[i]);
                if (under == nullptr) continue;
                for (int i = 0; i < values; ++i)
                {
                    const int see = over == nullptr ? 255 : 255 - reinterpret_cast<const juce::PixelARGB*> (over + (i & ~3))->getAlpha();
                    sum[i] = (juce::uint16) (sum[i] + (under[i] * see + 127) / 255);
                }
            }
            auto* d = dst.getLinePointer (by - by0);
            for (int b = 0; b < bx1 - bx0; ++b, sum += 4 * f, d += 4)
            {
                juce::uint32 total[4] = {};
                for (int i = 0; i < f; ++i) for (int c = 0; c < 4; ++c) total[c] += sum[4 * i + c];
                for (int c = 0; c < 4; ++c) d[c] = (juce::uint8) (total[c] / area);
            }
        }
    }
    g.setOpacity (1.0f);
    g.drawImageTransformed (small, juce::AffineTransform::translation ((float) bx0, (float) by0).scaled ((float) f)
                                       .translated ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
}

//==============================================================================
bool WaveRaster::sample()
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
    if (n < 2) return false;

    const float right = a.getRight(), pxPerPoint = (float) ((double) per / framesPerPixel);
    firstPointX = (float) ((double) right - (position - ((double) b0 + 0.5) * (double) per) / framesPerPixel) * scale + phase.x - (float) origin.x;
    pointStep = pxPerPoint * scale;
    const float zero = toImageY (layout.zeroY), th = toImageY (layout.thresholdY);
    for (size_t i = 0; i < (size_t) columns; ++i)
    {
        const float px = ((float) (origin.x + (int) i) + 0.5f - phase.x) / scale;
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
    return true;
}

void WaveRaster::smooth (const std::vector<float>& source, std::vector<float>& result, int radius)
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

void WaveRaster::renderGlow()
{
    const auto across = (size_t) glowW, cells = across * (size_t) glowH;
    glow.assign (cells, 0.0f);
    glowScratch.assign (cells + across, 0.0f);   // one more row, always empty
    strokeFrom.assign (across, glowH);
    strokeTo.assign (across, -1);

    // a wide stroke (two cells) along the line at low resolution: every pixel column adds its piece of it, so it glides
    // as it scrolls ...
    const float toCell = 1.0f / glowCell;
    int c0 = glowW, c1 = -1;
    for (int x = 0; x < columns; ++x)
    {
        const auto i = (size_t) x;
        if (gainShow[i] <= 0.0f) continue;
        const float rise = 0.5f * std::abs (gain[(size_t) juce::jmin (columns - 1, x + 1)] - gain[(size_t) juce::jmax (0, x - 1)]);
        const float lo = (gain[i] - 0.5f * rise) * toCell - 1.0f, hi = (gain[i] + 0.5f * rise) * toCell + 1.0f;
        const int c = juce::jmin (glowW - 1, (int) ((float) x * toCell));
        const float density = 0.4f * gainShow[i] * 2.0f * std::sqrt (1.0f + rise * rise) * toCell / (hi - lo);
        const int y0 = juce::jmax (0, (int) lo), y1 = juce::jmin (glowH - 1, (int) hi);
        for (int row = y0; row <= y1; ++row)
            glow[(size_t) row * across + (size_t) c] += density * clamp01 (juce::jmin ((float) row + 1.0f, hi) - juce::jmax ((float) row, lo));
        strokeFrom[(size_t) c] = juce::jmin (strokeFrom[(size_t) c], y0);
        strokeTo[(size_t) c] = juce::jmax (strokeTo[(size_t) c], y1);
        c0 = juce::jmin (c0, c);
        c1 = juce::jmax (c1, c);
    }
    for (auto& v : glow) v = juce::jmin (v, 0.5f);

    // ... blurred with two boxes of five cells, where there is any
    constexpr int r = 2, reach = 2 * r;
    constexpr float share = 1.0f / (float) (2 * r + 1);
    c0 = juce::jmax (0, c0 - reach);
    c1 = juce::jmin (glowW, c1 + reach + 1);
    sums.resize (across + 2 * (size_t) r);
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int y = 0; y < glowH; ++y)
        {
            const float* s = &glow[(size_t) y * across];
            float* d = &glowScratch[(size_t) y * across];
            float* wide = sums.data();                    // the row with its ends repeated: no limits to look at below
            for (int k = 0; k < r; ++k) { wide[k] = s[0]; wide[glowW + r + k] = s[glowW - 1]; }
            std::copy (s, s + glowW, wide + r);
            for (int x = c0; x < c1; ++x) d[x] = (wide[x] + wide[x + 1] + wide[x + 2] + wide[x + 3] + wide[x + 4]) * share;
        }
        auto row = [&] (int y) { return &glowScratch[(size_t) (y >= 0 && y < glowH ? y : glowH) * across]; };
        for (int y = 0; y < glowH; ++y)
        {
            const float *s0 = row (y - 2), *s1 = row (y - 1), *s2 = row (y), *s3 = row (y + 1), *s4 = row (y + 2);
            float* d = &glow[(size_t) y * across];
            for (int x = c0; x < c1; ++x) d[x] = (s0[x] + s1[x] + s2[x] + s3[x] + s4[x]) * share;
        }
    }
}

/** What stands still: the grid. */
void WaveRaster::renderStill()
{
    const int w = columns;
    const float right = layout.area.getRight();
    int evenFrom = w, evenTo = 0;      // columns that are not faded
    for (int x = 0; x < w; ++x)
    {
        const float px = ((float) (origin.x + x) + 0.5f - phase.x) / scale;
        const float shown = juce::jmin (clamp01 ((px - layout.area.getX()) / leftFade), clamp01 ((right - px) / rightFade));
        gridShow[(size_t) x] = shown;
        if (shown >= 1.0f) { evenFrom = juce::jmin (evenFrom, x); evenTo = x + 1; }
    }
    evenTo = juce::jmax (evenTo, evenFrom);

    if (still.isNull() || still.getWidth() < w) still = juce::Image (juce::Image::ARGB, w, rows, false);
    juce::Image::BitmapData bd (still, 0, 0, w, rows, juce::Image::BitmapData::writeOnly);
    const float gridHalf = 0.5f * fineLine * scale;
    for (int y = 0; y < rows; ++y)
    {
        const float yy = (float) y + 0.5f;
        rowFade[(size_t) y] = clamp01 ((layout.fadeTo - (yy - phase.y + (float) origin.y) / scale) / (layout.fadeTo - layout.fadeFrom));
        float grid = 0.0f;
        for (float db = 0.0f; db < 47.0f; db += 6.0f)
            grid = juce::jmax (grid, (db > 0.0f ? 0.035f : 0.12f) * clamp01 (gridHalf + 0.5f - std::abs (yy - toImageY (layout.zeroY + db * layout.pxPerDb))));
        gridRow[(size_t) y] = grid > 0.0f ? 1 : 0;

        auto* px = reinterpret_cast<juce::uint32*> (bd.getLinePointer (y));
        auto at = [grid] (float shown) { const float l = grid * shown; return pack (l, l, l, l); };
        if (grid <= 0.0f) { std::fill (px, px + w, 0u); continue; }
        for (int x = 0; x < evenFrom; ++x) px[x] = at (gridShow[(size_t) x]);
        std::fill (px + evenFrom, px + evenTo, at (1.0f));
        for (int x = evenTo; x < w; ++x) px[x] = at (gridShow[(size_t) x]);
    }
}

/** Makes room for the rows from `firstRow` down. The picture grows at once and shrinks after a while, in steps. */
void WaveRaster::fitImage (int firstRow)
{
    constexpr int step = 48;
    const int wanted = juce::jlimit (0, rows - 1, firstRow) / step * step;
    roomFor = wanted > imageTop ? roomFor + 1 : 0;
    if (! image.isNull() && image.getWidth() >= columns && wanted >= imageTop && roomFor < 120) return;
    imageTop = wanted;
    roomFor = 0;
    image = juce::Image (juce::Image::ARGB, columns, rows - imageTop, false);
}

/** Where down each block of columns a pixel depends on more than its row. Everything above and below is empty or even. */
void WaveRaster::findBlocks()
{
    constexpr float far = 1.0e6f;
    for (auto& b : blocks)
    {
        b = { b.x, b.width };
        b.bodyFrom = b.bodySolid = far;
        b.gainTo = b.gainSolid = -far;
        float solid = -far, gainSolid = far;
        bool even = true, evenGain = true;
        for (int x = b.x; x < b.x + b.width; ++x)
        {
            const auto i = (size_t) x;
            const float soft = 0.5f / softKept[i], softG = 0.5f / softGain[i];
            if (levelShow[i] > 0.0f) b.bodyFrom = juce::jmin (b.bodyFrom, kept[i] - soft);
            solid = juce::jmax (solid, kept[i] + soft);
            even &= levelShow[i] >= 1.0f;
            evenGain &= gainShow[i] >= 1.0f;
            if (gainShow[i] <= 0.0f) continue;
            b.gainTo = juce::jmax (b.gainTo, gain[i] + softG);
            gainSolid = juce::jmin (gainSolid, gain[i] - softG);
        }
        if (even) b.bodySolid = solid;
        if (evenGain) b.gainSolid = gainSolid;

        if (glowH <= 0) continue;
        constexpr int reach = 4;   // of the blur
        const int c0 = juce::jmax (0, glowIndex[(size_t) b.x] - reach), c1 = juce::jmin (glowW - 1, glowIndex[(size_t) (b.x + b.width - 1)] + 1 + reach);
        b.glowFrom = *std::min_element (strokeFrom.begin() + c0, strokeFrom.begin() + c1 + 1) - reach;
        b.glowTo = *std::max_element (strokeTo.begin() + c0, strokeTo.begin() + c1 + 1);
        if (b.glowTo >= 0) b.glowTo += reach;
    }
}

//==============================================================================
/** Both kinds of line work the same way: sixteen columns at a time, row by row, where the line is about level (for some of them
    a row is off the line: nothing is added there), or each column by itself where that makes fewer pixels to look at. */
void WaveRaster::stroke (juce::Image::BitmapData& bd, const std::vector<float>& y, const std::vector<float>& show, float width,
                         juce::Colour colour, float alpha)
{
    const int w = columns, rowStep = bd.lineStride / 4;
    const float half = 0.5f * width * scale, full = juce::jmin (1.0f, 2.0f * half), beside = clamp01 (half - 0.5f), wide = half + 0.5f;
    const auto ink = colour.getARGB() | 0xff000000u;
    auto pixels = [&] (int x, int row) { return reinterpret_cast<juce::uint32*> (bd.data + (row - imageTop) * bd.lineStride) + x; };

    // how far the line runs up or down within a column; one more at each end, so there are no limits to look at below
    padded[0] = y[0];
    std::copy (y.begin(), y.begin() + w, padded.begin() + 1);
    std::fill (padded.begin() + w + 1, padded.end(), y[(size_t) w - 1]);
    const float* ys = padded.data() + 1;
    float* run = runs.data() + 1;
    run[-1] = 0.0f;
    for (int x = 0; x < w; ++x) run[x] = 0.25f * std::abs (ys[x + 1] - ys[x - 1]);
    std::fill (run + w, runs.data() + runs.size(), 0.0f);

    // a steep stretch in the next column is wider than that column: it covers part of this one
    auto next = [] (float yy, float centre, float reach) { return clamp01 (reach - 0.5f) * clamp01 (reach + 0.5f - std::abs (yy - centre)); };

    float level[side], top[side], bottom[side], reach[side], perStretch[side];
    for (int x0 = 0; x0 < w; x0 += side)
    {
        const int n = juce::jmin (side, w - x0);
        const float *v = ys + x0, *u = run + x0;
        float strongest = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float strength = 256.0f * alpha * show[(size_t) (x0 + i)];
            level[i] = strength < visible ? 0.0f : strength;
            strongest = juce::jmax (strongest, level[i]);
        }
        if (strongest <= 0.0f) continue;

        bool leaning = false;
        float from = 1.0e6f, to = -1.0e6f, alone = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float stretch = std::sqrt (1.0f + 4.0f * u[i] * u[i]);
            perStretch[i] = 1.0f / stretch;
            reach[i] = juce::jmin (wide * stretch, wide + u[i]);
            top[i] = v[i] - reach[i];
            bottom[i] = v[i] + reach[i];
            if (beside > 0.0f)
                for (int k : { i - 1, i + 1 })
                    if (u[k] > 0.5f)
                    {
                        top[i] = juce::jmin (top[i], v[k] - u[k] - 0.5f);
                        bottom[i] = juce::jmax (bottom[i], v[k] + u[k] + 0.5f);
                        leaning = true;
                    }
            if (level[i] <= 0.0f) continue;
            from = juce::jmin (from, top[i]);
            to = juce::jmax (to, bottom[i]);
            alone += bottom[i] - top[i] + columnCost;
        }

        const int y0 = juce::jmax (imageTop, rowOf (from - 0.5f)), y1 = juce::jmin (rows - 1, rowOf (to - 0.5f) + 1);
        if ((float) ((y1 - y0 + 1) * side) <= alone)
        {
            for (int row = y0; row <= y1; ++row)
            {
                const float yy = (float) row + 0.5f, here = rowFade[(size_t) row];
                auto* px = pixels (x0, row);
                if (! leaning)
                    for (int i = 0; i < n; ++i)
                    {
                        const float off = std::abs (yy - v[i]);
                        const float cover = juce::jmax (0.0f, juce::jmin (juce::jmin (full, wide - off * perStretch[i]), reach[i] - off));
                        blend (px[i], ink, (juce::uint32) (int) (level[i] * cover * here + 0.5f));
                    }
                else
                    for (int i = 0; i < n; ++i)
                    {
                        const float off = std::abs (yy - v[i]);
                        const float own = juce::jmin (juce::jmin (full, wide - off * perStretch[i]), reach[i] - off);
                        const float cover = juce::jmax (0.0f, juce::jmax (own, beside * juce::jmax (next (yy, v[i - 1], u[i - 1]), next (yy, v[i + 1], u[i + 1]))));
                        blend (px[i], ink, (juce::uint32) (int) (level[i] * cover * here + 0.5f));
                    }
            }
            continue;
        }
        for (int i = 0; i < n; ++i)
        {
            if (level[i] <= 0.0f) continue;
            const int first = juce::jmax (imageTop, rowOf (top[i] - 0.5f)), count = juce::jmin (rows - 1, rowOf (bottom[i] - 0.5f) + 1) - first + 1;
            const float centre = v[i], per = perStretch[i], r = reach[i], strength = level[i], before = v[i - 1], after = v[i + 1], ub = u[i - 1], ua = u[i + 1];
            const float* here = rowFade.data() + first;
            float* amount = covers.data();
            for (int k = 0; k < count; ++k)
            {
                const float yy = (float) (first + k) + 0.5f, off = std::abs (yy - centre);
                const float own = juce::jmin (juce::jmin (full, wide - off * per), r - off);
                const float cover = juce::jmax (0.0f, juce::jmax (own, beside * juce::jmax (next (yy, before, ub), next (yy, after, ua))));
                amount[k] = strength * cover * here[k] + 0.5f;
            }
            auto* px = pixels (x0 + i, first);
            for (int k = 0; k < count; ++k, px += rowStep) blend (*px, ink, (juce::uint32) (int) amount[k]);
        }
    }
}

void WaveRaster::strokePoints (juce::Image::BitmapData& bd, float Point::* value, float leanTo, float towards, const std::vector<float>& show,
                               float width, juce::Colour colour, float alpha, float firstRow, float lastRow, bool fadesDown)
{
    const int w = columns, rowStep = bd.lineStride / 4;
    const float half = 0.5f * width * scale, reach = half + 0.5f, full = juce::jmin (1.0f, 2.0f * half), step = pointStep;
    const auto ink = colour.getARGB() | 0xff000000u;
    const int lastPiece = (int) points.size() - 2;
    const int rowMin = juce::jmax (imageTop, (int) std::floor (firstRow)), rowMax = juce::jmin (rows - 1, (int) std::ceil (lastRow) - 1);
    if (lastPiece < 0 || rowMax < rowMin) return;
    const float* const down = fadesDown ? rowFade.data() : rowEven.data();
    auto pixels = [&] (int x, int row) { return reinterpret_cast<juce::uint32*> (bd.data + (row - imageTop) * bd.lineStride) + x; };
    moved.resize (points.size());
    for (size_t k = 0; k < points.size(); ++k) moved[k] = points[k].*value + (leanTo - points[k].*value) * towards;
    const float* const ys = moved.data();

    // the pieces near each column: from (x, y) relative to the column's middle, one step across and ey down
    constexpr int most = 8;
    struct Pieces { float x[side], y[side], ey[side], perLength[side], top[side], bottom[side]; } pieces[most];
    const int slots = juce::jmin (most, (int) (2.0f * reach / step) + 2);
    int k0[side], k1[side];
    float level[side], top[side], bottom[side], nearest[side], steep[side];

    for (int x0 = 0; x0 < w; x0 += side)
    {
        const int n = juce::jmin (side, w - x0);
        float strongest = 0.0f;
        for (int i = 0; i < side; ++i)
        {
            const float strength = i < n ? 256.0f * alpha * show[(size_t) (x0 + i)] : 0.0f, xc = (float) (x0 + i) + 0.5f;
            k0[i] = juce::jmax (0, (int) std::floor ((xc - reach - firstPointX) / step));
            k1[i] = juce::jmin (lastPiece, (int) std::floor ((xc + reach - firstPointX) / step));
            level[i] = strength < visible || k1[i] < k0[i] ? 0.0f : strength;
            strongest = juce::jmax (strongest, level[i]);
            top[i] = 1.0e6f;
            bottom[i] = -1.0e6f;
        }
        if (strongest <= 0.0f) continue;
        for (int s = 0; s < slots; ++s)
        {
            auto& p = pieces[s];
            for (int i = 0; i < side; ++i)
            {
                const int k = juce::jlimit (0, lastPiece, juce::jmin (k0[i] + s, k1[i]));   // (the last one again where there are fewer)
                p.x[i] = firstPointX + (float) k * step - ((float) (x0 + i) + 0.5f);
                p.y[i] = ys[k];
                p.ey[i] = ys[k + 1] - ys[k];
            }
            for (int i = 0; i < side; ++i)
            {
                p.perLength[i] = 1.0f / (step * step + p.ey[i] * p.ey[i]);
                const float a = p.y[i] + p.ey[i] * clamp01 ((-reach - p.x[i]) / step), b = p.y[i] + p.ey[i] * clamp01 ((reach - p.x[i]) / step);   // the stretch near this column
                p.top[i] = juce::jmin (a, b);
                p.bottom[i] = juce::jmax (a, b);
                top[i] = juce::jmin (top[i], p.top[i]);
                bottom[i] = juce::jmax (bottom[i], p.bottom[i]);
            }
        }

        float first = 1.0e6f, last = -1.0e6f, alone = 0.0f;
        bool anySteep = false;
        for (int i = 0; i < n; ++i)
        {
            steep[i] = bottom[i] - top[i] > 12.0f ? level[i] : 0.0f;
            if (steep[i] > 0.0f) { level[i] = 0.0f; anySteep = true; }
            if (level[i] <= 0.0f) continue;
            first = juce::jmin (first, top[i]);
            last = juce::jmax (last, bottom[i]);
            alone += bottom[i] - top[i] + 2.0f * reach + columnCost;
        }
        if ((last - first + 2.0f * reach + 1.0f) * (float) side > alone)
        {
            for (int i = 0; i < n; ++i) if (level[i] > 0.0f) steep[i] = level[i];
            first = 1.0e6f;
            last = -1.0e6f;
            anySteep = true;
        }

        const int y0 = juce::jmax (rowMin, rowOf (first - reach)), y1 = juce::jmin (rowMax, rowOf (last + reach) + 1);
        for (int row = y0; row <= y1; ++row)
        {
            const float yy = (float) row + 0.5f, here = down[row];
            for (int i = 0; i < side; ++i) nearest[i] = 1.0e9f;
            for (int s = 0; s < slots; ++s)
            {
                const auto& p = pieces[s];
                for (int i = 0; i < side; ++i)
                {
                    const float along = clamp01 (((yy - p.y[i]) * p.ey[i] - p.x[i] * step) * p.perLength[i]);
                    nearest[i] = juce::jmin (nearest[i], squared (p.x[i] + along * step) + squared (p.y[i] + along * p.ey[i] - yy));
                }
            }
            auto* px = pixels (x0, row);
            for (int i = 0; i < n; ++i)
            {
                const float cover = juce::jmax (0.0f, juce::jmin (full, reach - std::sqrt (nearest[i])));
                blend (px[i], ink, (juce::uint32) (int) (level[i] * cover * here + 0.5f));
            }
        }
        if (! anySteep) continue;

        for (int i = 0; i < n; ++i)
        {
            if (steep[i] <= 0.0f) continue;
            const int start = juce::jmax (rowMin, rowOf (top[i] - reach)), count = juce::jmin (rowMax, rowOf (bottom[i] + reach) + 1) - start + 1;
            if (count <= 0) continue;
            float* amount = covers.data();
            std::fill (amount, amount + count, 1.0e9f);
            for (int s = 0; s <= juce::jmin (slots - 1, k1[i] - k0[i]); ++s)
            {
                const float x = pieces[s].x[i], y = pieces[s].y[i], ey = pieces[s].ey[i], perLength = pieces[s].perLength[i];
                const int from = juce::jmax (0, rowOf (pieces[s].top[i] - reach) - start), to = juce::jmin (count, rowOf (pieces[s].bottom[i] + reach) + 2 - start);
                for (int k = from; k < to; ++k)   // (further off it cannot reach)
                {
                    const float yy = (float) (start + k) + 0.5f, along = clamp01 (((yy - y) * ey - x * step) * perLength);
                    amount[k] = juce::jmin (amount[k], squared (x + along * step) + squared (y + along * ey - yy));
                }
            }
            const float* here = down + start;
            const float strength = steep[i];
            for (int k = 0; k < count; ++k)
                amount[k] = strength * juce::jmax (0.0f, juce::jmin (full, reach - std::sqrt (amount[k]))) * here[k] + 0.5f;
            auto* px = pixels (x0 + i, start);
            for (int k = 0; k < count; ++k, px += rowStep) blend (*px, ink, (juce::uint32) (int) amount[k]);
        }
    }
}

//==============================================================================
/** What scrolls by. A pixel of the fills depends on its row alone but for the edges of the shapes, where the glow is and where
    the picture fades out at the sides: only those are computed one by one, in blocks of columns. */
void WaveRaster::render()
{
    const int w = columns, h = rows;
    const float zero = toImageY (layout.zeroY), th = toImageY (layout.thresholdY), floorY = toImageY (layout.floorY);
    empty = ! sample();
    if (empty) return;

    // a steep edge crosses several rows within one column: spread it over as many
    auto softness = [w] (const std::vector<float>& y, std::vector<float>& s)
    {
        for (int x = 0; x < w; ++x)
            s[(size_t) x] = 1.0f / juce::jmax (1.0f, 0.5f * std::abs (y[(size_t) juce::jmin (w - 1, x + 1)] - y[(size_t) juce::jmax (0, x - 1)]));
    };
    softness (kept, softKept);
    softness (gain, softGain);
    const bool reduces = *std::max_element (gainShow.begin(), gainShow.end()) > 0.0f;
    const float deepest = *std::max_element (gain.begin(), gain.end());
    glowH = juce::jlimit (1, (int) std::ceil ((float) h / glowCell) + 1, (int) std::ceil (deepest / glowCell) + 7);
    const int glowEnd = juce::jmin (h, (int) ((float) glowH * glowCell));
    if (reduces) renderGlow();
    else glowH = 0;

    float highest = (float) h;
    for (const auto& p : points) highest = juce::jmin (highest, p.in - 3.0f);                                               // the outline
    for (size_t i = 0; i < (size_t) w; ++i) highest = juce::jmin (highest, kept[i] - 0.5f / softKept[i]);   // the body's soft edge
    const int firstRow = reduces ? 0 : juce::jmax (0, (int) std::floor (highest));
    empty = firstRow >= h;
    if (empty) return;
    fitImage (firstRow);
    findBlocks();

    juce::Image::BitmapData bd (image, 0, 0, w, h - imageTop, juce::Image::BitmapData::writeOnly);
    const auto body = style::waveBottom(), purple = style::grColour();
    const float br = body.getFloatRed(), bg = body.getFloatGreen(), bb = body.getFloatBlue();
    const float pr = purple.getFloatRed(), pg = purple.getFloatGreen(), pb = purple.getFloatBlue();
    const float gainDepth = 7.0f * layout.pxPerDb * scale;

    // one glow row stretched to the pixels of a block
    auto stretchRow = [&] (Block& b, int slot, int row)
    {
        row = juce::jmin (row, glowH - 1);
        if (b.glowHeld[slot] == row) return;
        b.glowHeld[slot] = row;
        float* d = glowRow[slot].data() + b.x;
        const float *s = &glow[(size_t) row * (size_t) glowW], *mix = glowMix.data() + b.x;
        const int* index = glowIndex.data() + b.x;
        for (int i = 0; i < b.width; ++i) d[i] = s[index[i]] + (s[index[i] + 1] - s[index[i]]) * mix[i];
    };
    // the body (opacity c) under the gain reduction (opacity p)
    auto colour = [=] (float c, float p)
    {
        const float k = 1.0f - p;
        return pack (c * k + p, br * c * k + pr * p, bg * c * k + pg * p, bb * c * k + pb * p);
    };

    for (int y = imageTop; y < h; ++y)
    {
        auto* line0 = reinterpret_cast<juce::uint32*> (bd.getLinePointer (y - imageTop));
        if (y < firstRow) { std::fill (line0, line0 + w, 0u); continue; }
        const float yy = (float) y + 0.5f;
        const bool upper = y < glowEnd;
        const float bodyAlpha = upper || yy > th - 1.0f ? rowFade[(size_t) y] * juce::jmap (clamp01 ((yy - th) / (floorY - th)), 0.5f, 0.07f) : 0.0f;
        const float gainAlpha = upper ? juce::jmap (clamp01 ((yy - zero) / gainDepth), 0.22f, 0.6f) * clamp01 (yy - zero + 0.5f) : 0.0f;
        const float glowAt = juce::jmax (0.0f, yy / glowCell - 0.5f), mix = glowAt - std::floor (glowAt);
        const int r0 = (int) glowAt;
        const auto evenBody = colour (bodyAlpha, 0.0f), evenGain = colour (0.0f, gainAlpha), evenBoth = colour (bodyAlpha, gainAlpha);

        for (auto& b : blocks)
        {
            auto* px = line0 + b.x;
            const int n = b.width;
            const bool anyBody = bodyAlpha > 0.0f && yy > b.bodyFrom, solidBody = yy >= b.bodySolid;
            const bool fill = gainAlpha > 0.0f && yy < b.gainTo, shine = upper && glowH > 0 && r0 + 1 >= b.glowFrom && r0 <= b.glowTo;
            const float *pk = kept.data() + b.x, *sk = softKept.data() + b.x, *show = levelShow.data() + b.x;

            if (! fill && ! shine)
            {
                if (! anyBody) std::fill (px, px + n, 0u);
                else if (solidBody) std::fill (px, px + n, evenBody);
                else
                    for (int i = 0; i < n; ++i)
                    {
                        const float c = clamp01 ((yy - pk[i]) * sk[i] + 0.5f) * bodyAlpha * show[i];
                        px[i] = pack (c, br * c, bg * c, bb * c);
                    }
                continue;
            }
            if (! shine && yy <= b.gainSolid && (! anyBody || solidBody)) { std::fill (px, px + n, anyBody ? evenBoth : evenGain); continue; }

            const float *g0 = glowRow[r0 & 1].data() + b.x, *g1 = glowRow[(r0 + 1) & 1].data() + b.x;
            if (glowH > 0)
            {
                stretchRow (b, r0 & 1, r0);
                stretchRow (b, (r0 + 1) & 1, r0 + 1);
            }
            const float *pga = gain.data() + b.x, *sga = softGain.data() + b.x, *gain0 = gainShow.data() + b.x;
            for (int i = 0; i < n; ++i)
            {
                const float c = clamp01 ((yy - pk[i]) * sk[i] + 0.5f) * bodyAlpha * show[i];
                const float f = clamp01 ((pga[i] - yy) * sga[i] + 0.5f) * gainAlpha * gain0[i], s = clamp01 (g0[i] + (g1[i] - g0[i]) * mix);
                const float p = f + s - f * s, k = 1.0f - p;
                px[i] = pack (c * k + p, br * c * k + pr * p, bg * c * k + pg * p, bb * c * k + pb * p);
            }
        }
    }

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

    if (reduces)
        for (int k = gainThreads; k >= 0; --k)
            strokePoints (bd, &Point::gain, zero, (float) k / (float) (gainThreads + 1), gainShow, (k > 0 ? 1.0f : 1.6f) * fineLine, purple,
                          k > 0 ? 0.5f - 0.07f * (float) k : 1.0f, zero - 0.5f * scale, (float) h, false);
}

} // namespace stmaster
