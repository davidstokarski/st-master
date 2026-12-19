#include "Display.h"

namespace stmaster
{

namespace
{
    float raw (const StMasterProcessor& p, const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }

    // The drawing, in design px from the display's top left (it starts right under the header).
    constexpr float plotTop = 45.6f, plotHeight = 499.2f;        // 0 dB, and the height of the whole dB range
    constexpr float floorFromBottom = 0.4f;                      // the body has thinned out here, at the footer
    constexpr float fadeShare = 0.3f;                            // of the window's height: the levels fade out over this
    constexpr float headerHeight = 44.0f;
    constexpr float leftFadePx = 64.0f, rightFadePx = 29.0f;
    constexpr float fineLine = 0.8f;
    constexpr float scaleInset = 2.4f;                           // the dB numbers end this far from the plot's right end
    constexpr float lineStart = 120.0f;                          // the threshold line begins beside the Delta button
    constexpr float dipsApart = 43.0f;                           // the numbers under the line are at least this far apart
    constexpr int threadsBelow = 5, gainThreads = 5;             // nested lines besides the main one

    float clamp01 (float v) noexcept { return juce::jmin (1.0f, juce::jmax (0.0f, v)); }

    /** Warm white a little lighter: lines and names on the dark display. */
    juce::Colour accentInk (float white) { return style::thresholdColour().interpolatedWith (juce::Colours::white, white); }
    /** Fill of the small dark things that lie on the display. */
    juce::Colour chipFill() { const auto& t = st::Theme::get(); return t.bg1.interpolatedWith (t.bg2, 0.6f); }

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

    /** Colour (0..1) with alpha a over a premultiplied pixel. */
    inline void blend (juce::PixelARGB& p, float r, float g, float b, float a) noexcept
    {
        const float keep = 1.0f - a;
        auto mix = [keep] (juce::uint8 old, float add) { return (juce::uint8) juce::jmin (255.0f, (float) old * keep + add * 255.0f + 0.5f); };
        p.setARGB (mix (p.getAlpha(), a), mix (p.getRed(), r * a), mix (p.getGreen(), g * a), mix (p.getBlue(), b * a));
    }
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

void WaveRaster::draw (juce::Graphics& g, const juce::Component& owner)
{
    if (reader == nullptr || layout.area.isEmpty()) return;
    prepare (g, owner);
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::translation ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
    if (image.getWidth() > columns) g.reduceClipRegion (0, 0, columns, image.getHeight());
    g.setOpacity (1.0f);
    g.drawImageAt (image, 0, 0);
}

void WaveRaster::drawSoft (juce::Graphics& g, const juce::Component& owner)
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

float WaveRaster::levelFade (float imageY) const noexcept
{
    const float y = (imageY - phase.y + (float) origin.y) / scale;
    return clamp01 ((layout.fadeTo - y) / (layout.fadeTo - layout.fadeFrom));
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

void WaveRaster::stroke (juce::Image::BitmapData& bd, const std::vector<float>& y, const std::vector<float>& show, float width,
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

void WaveRaster::strokePoints (juce::Image::BitmapData& bd, float Point::* value, float from, float towards, const std::vector<float>& show,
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

void WaveRaster::render()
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

//==============================================================================
WaveDisplay::WaveDisplay (StMasterProcessor& p) : proc (p), reader (p.getEngine().history, 4096, 0.0f)
{
    setTooltip ("Your input, scrolling: grey up to the threshold, a faint outline above it; purple from the top = gain reduction. "
                "Drag the threshold line or its readout.");
    setInterceptsMouseClicks (true, true);
    shownThreshold = threshold();
    deltaOnFade.snap (deltaOn() ? 1.0f : 0.0f);
}

WaveDisplay::~WaveDisplay() = default;

float WaveDisplay::threshold() const { return raw (proc, ids::threshold); }
bool WaveDisplay::deltaOn() const { return raw (proc, ids::delta) > 0.5f; }

juce::Rectangle<float> WaveDisplay::getPlot() const { return { 0.0f, plotTop, plotRight, plotHeight }; }

float WaveDisplay::dbToY (float db) const
{
    return plotTop - plotHeight * juce::jlimit (-dbRange, 0.0f, db) / dbRange;
}

juce::Rectangle<float> WaveDisplay::readoutBounds() const
{
    return juce::Rectangle<float> (17.6f, dbToY (threshold()) - 11.2f, 65.6f, 22.4f);
}

juce::Rectangle<float> WaveDisplay::deltaBounds() const
{
    return juce::Rectangle<float> (89.6f, dbToY (threshold()) - 10.4f, 24.0f, 20.8f);
}

bool WaveDisplay::overLine (juce::Point<float> p) const
{
    if (readoutBounds().expanded (4.0f).contains (p)) return true;
    const auto r = getPlot();
    return p.x < r.getRight() && std::abs (p.y - dbToY (threshold())) < 5.0f;
}

void WaveDisplay::repaintPlot()
{
    repaint (getLocalBounds().withWidth ((int) std::ceil (liveX()) + 1));   // the numbers beside it stay as they are
}

void WaveDisplay::tick (double dt)
{
    reader.update();
    const double before = scroll.getPosition();
    const double pos = scroll.update (dt, reader.end(), reader.getFrameRate());
    const bool hovering = hoverReadout || hoverLine || dragging || deltaHeld;
    hoverFade.setTarget (hovering ? 1.0f : 0.0f);
    deltaHoverFade.setTarget (hoverDelta || deltaHeld ? 1.0f : 0.0f);
    deltaOnFade.setTarget (deltaOn() ? 1.0f : 0.0f);
    bool changed = std::abs (pos - before) > 1.0e-3 || dragging;
    changed |= hoverFade.tick (dt, 12.0f);
    changed |= deltaHoverFade.tick (dt, 12.0f);
    changed |= deltaOnFade.tick (dt, 16.0f);

    // the threshold also moves from the dial below, automation, undo and presets
    const float th = threshold();
    changed |= ! juce::exactlyEqual (th, shownThreshold);
    shownThreshold = th;
    if (entry != nullptr) entry->setBounds (entryBounds());
    if (changed) repaintPlot();
}

void WaveDisplay::updateRaster()
{
    WaveRaster::Layout l;
    const float height = (float) getHeight();
    l.area = getLocalBounds().toFloat().withWidth (liveX());
    l.zeroY = plotTop;
    l.pxPerDb = plotHeight / dbRange;
    l.thresholdY = dbToY (threshold());
    l.floorY = l.fadeTo = height - floorFromBottom;
    l.fadeFrom = l.fadeTo - (height + headerHeight - floorFromBottom) * fadeShare;
    raster.set (reader, scroll.getPosition(), framesPerPixel(), l);
}

void WaveDisplay::paintScene (juce::Graphics& g)
{
    updateRaster();
    raster.drawSoft (g, *this);
    const auto clip = g.getClipBounds().toFloat();
    if (clip.getRight() > liveX()) paintScale (g);
    const float y = dbToY (threshold());
    if (clip.getY() > y + 30.0f || clip.getBottom() < y - 30.0f) return;
    paintDips (g);
    paintThreshold (g);
    paintReadout (g);
}

void WaveDisplay::paint (juce::Graphics& g)
{
    updateRaster();
    raster.draw (g, *this);
    if (g.getClipBounds().getRight() > (int) std::ceil (liveX()) + 1) paintScale (g);
    paintDips (g);
    paintThreshold (g);
    paintReadout (g);
}

void WaveDisplay::paintScale (juce::Graphics& g) const
{
    g.setFont (st::fonts::medium (11.6f));
    g.setColour (st::Theme::get().textFaint);
    const float left = liveX() + 2.0f, right = plotRight - scaleInset;
    for (float db : { 0.0f, -3.0f, -6.0f, -12.0f, -18.0f, -24.0f, -36.0f })
        g.drawText (db < 0.0f ? juce::String ((int) db) : juce::String ("0"), juce::Rectangle<float> (left, dbToY (db) - 8.0f, right - left, 16.0f),
                    juce::Justification::centredRight, false);
}

void WaveDisplay::findDips()
{
    // every hit gets a number: where nothing within `apart` px on either side goes deeper. Judged on whole frames, not on
    // what is on screen, so a number belongs to its hit while it scrolls along.
    dips.clear();
    const double fpp = framesPerPixel(), pos = scroll.getPosition();
    const int64_t around = juce::jmax ((int64_t) 1, (int64_t) std::llround ((double) dipsApart * fpp));
    const int64_t oldest = (int64_t) reader.begin(), newest = juce::jmin ((int64_t) reader.end() - 1, (int64_t) pos);
    auto at = [this] (int64_t f) { return reader.at ((uint32_t) f).grDb; };
    for (int64_t f = juce::jmax (oldest, (int64_t) (pos - (double) liveX() * fpp)); f <= newest; ++f)
    {
        const float gr = at (f);
        if (gr >= -0.25f || (f > oldest && at (f - 1) <= gr) || (f < newest && at (f + 1) < gr)) continue;
        bool deepest = true;
        for (int64_t k = 2; k <= around && deepest; ++k)
            deepest = (f - k < oldest || at (f - k) > gr) && (f + k > newest || at (f + k) >= gr);
        if (deepest) dips.push_back ({ (float) (liveX() - (pos - (double) f) / fpp), gr });
    }
}

void WaveDisplay::paintDips (juce::Graphics& g)
{
    findDips();
    const auto& t = st::Theme::get();
    const auto font = st::fonts::semibold (10.65f);
    const float y = dbToY (threshold()) + 16.0f, right = liveX();
    g.setFont (font);
    for (const auto& d : dips)
    {
        const float a = juce::jmin (clamp01 ((d.x - lineStart + 8.0f) / 16.0f), clamp01 ((right - dipsApart + 12.0f - d.x) / 12.0f));
        if (a <= 0.0f) continue;
        const auto text = juce::String (d.db, 1);
        const auto pill = juce::Rectangle<float> (juce::jmax (27.2f, st::fonts::stringWidth (font, text) + 8.0f), 14.4f).withCentre ({ d.x, y });
        g.setColour (t.bg1.withAlpha (0.62f * a));
        g.fillRoundedRectangle (pill, 7.2f);
        g.setColour (style::grColour().interpolatedWith (juce::Colours::white, 0.45f).withAlpha (a));
        g.drawText (text, pill, juce::Justification::centred, false);
    }
}

void WaveDisplay::paintThreshold (juce::Graphics& g)
{
    const float y = dbToY (threshold()), lit = hoverFade.current, right = liveX();
    const auto ink = accentInk (0.25f).withAlpha (0.8f + 0.2f * lit);
    juce::ColourGradient fade (ink.withAlpha (0.0f), lineStart, 0.0f, ink.withAlpha (0.0f), right, 0.0f, false);
    const float length = juce::jmax (1.0f, right - lineStart);
    fade.addColour (juce::jmin (0.4, 14.0 / (double) length), ink);
    fade.addColour (juce::jmax (0.6, 1.0 - (double) (rightFadePx / length)), ink);
    g.setGradientFill (fade);
    const float thick = 1.2f + 0.3f * lit;
    g.fillRect (juce::Rectangle<float> (lineStart, y - 0.5f * thick, length, thick));
}

void WaveDisplay::paintReadout (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float lit = hoverFade.current;

    // the value
    const auto r = readoutBounds();
    const float rad = r.getHeight() * 0.5f;
    st::paint::softShadow (g, r.translated (0.0f, 2.0f), rad, 5.0f, 0.45f);
    g.setColour (chipFill());
    g.fillRoundedRectangle (r, rad);
    g.setColour (style::thresholdColour().withAlpha (0.2f + 0.08f * lit));
    g.fillRoundedRectangle (r, rad);
    g.setColour (accentInk (0.4f * lit));
    g.drawRoundedRectangle (r, rad, 1.28f);
    if (entry == nullptr)
    {
        g.setFont (st::fonts::semibold (13.55f));
        g.setColour (t.text);
        g.drawText (st::params::formatDb (threshold(), 2, false, false), r, juce::Justification::centred, false);
    }

    // Delta: lit in warm white while only the removed part is heard
    const float on = deltaOnFade.current, over = deltaHoverFade.current;
    const auto d = deltaBounds();
    g.setColour (chipFill().brighter (0.12f * over).withAlpha (0.9f).interpolatedWith (style::thresholdColour(), on));
    g.fillRoundedRectangle (d, 7.2f);
    g.setColour (juce::Colours::white.withAlpha (0.12f + 0.14f * over));
    g.drawRoundedRectangle (d.reduced (0.4f), 6.8f, 0.8f);
    st::icons::draw (g, st::icons::Icon::headphones, d.withSizeKeepingCentre (13.2f, 13.2f),
                     t.silkInkQuiet.interpolatedWith (t.text, juce::jmax (over, 0.5f * lit)).interpolatedWith (t.bg0, on), 1.3f);
    if (on > 0.01f)
    {
        const auto font = st::fonts::semibold (10.65f);
        const juce::String text ("Delta: only what is removed");
        const auto chip = juce::Rectangle<float> (lineStart, r.getCentreY() - 22.0f, st::fonts::stringWidth (font, text) + 12.0f, 14.4f);
        g.setColour (t.bg1.withAlpha (0.62f * on));
        g.fillRoundedRectangle (chip, 7.2f);
        g.setFont (font);
        g.setColour (accentInk (0.2f).withAlpha (on));
        g.drawText (text, chip, juce::Justification::centred, false);
    }
}

//==============================================================================
void WaveDisplay::mouseMove (const juce::MouseEvent& e)
{
    const bool line = overLine (e.position);
    const bool ro = readoutBounds().expanded (4.0f).contains (e.position) || deltaBounds().expanded (3.0f).contains (e.position);
    const bool dl = (ro || hoverReadout) && deltaBounds().expanded (2.0f).contains (e.position);
    if (line != hoverLine || ro != hoverReadout || dl != hoverDelta) { hoverLine = line; hoverReadout = ro; hoverDelta = dl; repaint(); }
    setMouseCursor (dl ? juce::MouseCursor::PointingHandCursor : (line ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor));
    setTooltip (dl ? juce::String ("Delta: hear only what is being removed. Click to switch it on / off, or press and hold to listen until you let go "
                     "(drag up or down while holding to move the threshold).")
                   : (line ? juce::String ("Threshold: drag down for more gain reduction (and more loudness unless 1:1 is on). Shift = fine, "
                             "double-click the readout to type a value (4 = -4.00 dB), ") + st::platform::kAltKey + "-click to reset."
                           : juce::String ("Your input, scrolling: grey up to the threshold, a faint outline above it; purple from the top = gain reduction.")));
}

void WaveDisplay::mouseExit (const juce::MouseEvent&)
{
    hoverLine = hoverReadout = hoverDelta = false;
    repaint();
}

void WaveDisplay::beginThresholdDrag (float y)
{
    dragging = true;
    dragStartDb = threshold();
    dragStartY = y;
    proc.undoManager.beginNewTransaction ("Threshold");
    proc.param (ids::threshold).beginChangeGesture();
}

void WaveDisplay::setThreshold (float db)
{
    auto& p = proc.param (ids::threshold);
    p.setValueNotifyingHost (p.convertTo0to1 (juce::jlimit (limits::thresholdMin, limits::thresholdMax, db)));
    repaint();
}

void WaveDisplay::endThresholdDrag()
{
    if (! dragging) return;
    dragging = false;
    proc.param (ids::threshold).endChangeGesture();
    proc.undoManager.setCurrentTransactionName ("Threshold  " + st::params::formatDb (threshold(), 2, true, false));
    repaint();
}

void WaveDisplay::mouseDown (const juce::MouseEvent& e)
{
    if (entry != nullptr) { entry.reset(); repaint(); }
    const bool onDelta = (hoverReadout || raw (proc, ids::delta) > 0.5f) && deltaBounds().expanded (2.0f).contains (e.position);
    if (onDelta)
    {
        // press: Delta on now; a long press ends when released, a click toggles
        deltaWasOn = raw (proc, ids::delta) > 0.5f;
        deltaHeld = true;
        deltaDownMs = juce::Time::getMillisecondCounterHiRes();
        if (! deltaWasOn)
        {
            auto& p = proc.param (ids::delta);
            p.beginChangeGesture(); p.setValueNotifyingHost (1.0f); p.endChangeGesture();
        }
        dragStartDb = threshold();
        dragStartY = e.position.y;
        return;
    }
    if (! overLine (e.position)) return;
    if (e.mods.isAltDown() || e.mods.isCommandDown())
    {
        auto& p = proc.param (ids::threshold);
        p.beginChangeGesture(); p.setValueNotifyingHost (p.getDefaultValue()); p.endChangeGesture();
        return;
    }
    beginThresholdDrag (e.position.y);
}

void WaveDisplay::mouseDrag (const juce::MouseEvent& e)
{
    const float dbPerPx = dbRange / getPlot().getHeight() * (e.mods.isShiftDown() ? 0.2f : 1.0f);
    if (deltaHeld)
    {
        // dragging while holding Delta moves the threshold
        if (! dragging && std::abs (e.position.y - dragStartY) > 3.0f) beginThresholdDrag (dragStartY);
        if (dragging) setThreshold (dragStartDb - (e.position.y - dragStartY) * dbPerPx);
        return;
    }
    if (! dragging) return;
    setThreshold (dragStartDb - (e.position.y - dragStartY) * dbPerPx);
}

void WaveDisplay::mouseUp (const juce::MouseEvent&)
{
    if (deltaHeld)
    {
        deltaHeld = false;
        const bool longPress = juce::Time::getMillisecondCounterHiRes() - deltaDownMs > 350.0 || dragging;
        // a click toggles (it was switched on at the press); a long press only lasts while held
        const bool keepOn = ! deltaWasOn && ! longPress;
        auto& p = proc.param (ids::delta);
        p.beginChangeGesture(); p.setValueNotifyingHost (keepOn ? 1.0f : 0.0f); p.endChangeGesture();
        proc.undoManager.setCurrentTransactionName (keepOn ? "Delta  On" : "Delta  Off");
        endThresholdDrag();
        repaint();
        return;
    }
    endThresholdDrag();
}

void WaveDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (readoutBounds().contains (e.position)) showEntry();
}

void WaveDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! overLine (e.position)) return;
    const float step = e.mods.isShiftDown() ? 0.05f : 0.25f;
    auto& p = proc.param (ids::threshold);
    p.beginChangeGesture();
    setThreshold (threshold() + (w.deltaY > 0 ? step : -step));
    p.endChangeGesture();
}

void WaveDisplay::showEntry()
{
    entry = std::make_unique<juce::TextEditor>();
    entry->setJustification (juce::Justification::centred);
    entry->setFont (st::fonts::semibold (13.55f));
    for (int id : { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId })
        entry->setColour (id, juce::Colours::transparentBlack);   // it types into the readout itself
    entry->setColour (juce::TextEditor::textColourId, st::Theme::get().text);
    entry->setIndents (0, 0);
    entry->setText (juce::String (threshold(), 2), false);
    entry->selectAll();
    addAndMakeVisible (*entry);
    entry->setBounds (entryBounds());
    entry->grabKeyboardFocus();
    auto commit = [this]
    {
        if (entry == nullptr) return;
        auto& p = proc.param (ids::threshold);
        const float v = p.convertFrom0to1 (p.getValueForText (entry->getText()));
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<WaveDisplay> (this)] { if (safe != nullptr) { safe->entry.reset(); safe->repaint(); } });
        proc.undoManager.beginNewTransaction();
        p.beginChangeGesture(); setThreshold (v); p.endChangeGesture();
        proc.undoManager.setCurrentTransactionName ("Threshold  " + st::params::formatDb (threshold(), 2, true, false));
    };
    entry->onReturnKey = commit;
    entry->onFocusLost = commit;
    entry->onEscapeKey = [this]
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<WaveDisplay> (this)] { if (safe != nullptr) { safe->entry.reset(); safe->repaint(); } });
    };
    repaint();
}

} // namespace stmaster
