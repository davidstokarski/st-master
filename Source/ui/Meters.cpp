#include "Meters.h"

namespace stmaster
{

namespace
{
    const char* readingNames[] = { "LUFS-I", "LUFS-S", "True peak", "Range LU", "Dynamics dB" };
    const char* readingTips[] = {
        "Integrated loudness of everything played since the last reset (what streaming services judge). Click to reset.",
        "Short-term loudness: the last 3 seconds. Click to reset all readings.",
        "Highest true (inter-sample) peak since the reset, in dBTP. Click to reset.",
        "Loudness range: how much the loudness moves between quiet and loud parts (LU). Click to reset.",
        "True peak minus integrated loudness: lower = denser, higher = more open and punchy. Click to reset." };

    // The drawing, in design px
    constexpr float corner = 16.0f;
    constexpr float aboveZero = 33.6f, belowBars = 48.0f;          // the box around 0 dB and -48 dB
    constexpr float firstMeter = 41.6f, meterStep = 44.8f;         // centres, from the box's left edge
    constexpr float barWidth = 5.6f, barGap = 3.2f, barRadius = 2.8f;
    constexpr float dividerX = 163.2f, openWidth = 320.0f;
    constexpr float readingStep = 94.4f, readingWidth = 128.0f;
    constexpr int shadowReach = 22;

    juce::Colour chipFill() { const auto& t = st::Theme::get(); return t.bg1.interpolatedWith (t.bg2, 0.6f); }
}

void MeterPanel::PenaltyButton::paintButton (juce::Graphics& window, bool over, bool down)
{
    still.draw (window, *this, getLocalBounds(), { over, down }, [&] (juce::Graphics& g)
    {
        const auto& t = st::Theme::get();
        const auto r = getLocalBounds().toFloat().reduced (0.4f);
        g.setColour (t.silkFaceTop.brighter (down ? 0.02f : (over ? 0.12f : 0.0f)).withAlpha (0.9f));
        g.fillRoundedRectangle (r, 7.6f);
        g.setColour (juce::Colours::white.withAlpha (over ? 0.22f : 0.13f));
        g.drawRoundedRectangle (r, 7.6f, 0.8f);
        g.setColour (over ? t.text : t.silkInk);
        g.setFont (st::fonts::semibold (12.6f));
        g.drawText (getButtonText(), r, juce::Justification::centred, false);
    });
}

MeterPanel::MeterPanel (StMasterProcessor& p) : proc (p)
{
    open.snap ((bool) proc.uiState.getProperty ("loudnessOpen", false) ? 1.0f : 0.0f);
    gr.maxDb = 0.0f;
    for (auto& b : gr.bars) { b.level = 0.0f; b.hold = 0.0f; }
    penaltyButton.setTooltip ("How streaming services will turn your track up or down, and a preview at their level");
    penaltyButton.onClick = [this] { if (onPenalty) onPenalty(); };
    addAndMakeVisible (penaltyButton);
    setInterceptsMouseClicks (true, true);
    setPaintingIsUnclipped (true);   // the shadow fades out beyond our edges
    refreshReadings();
}

void MeterPanel::setLoudnessOpen (bool b, bool animate)
{
    proc.uiState.setProperty ("loudnessOpen", b, nullptr);
    open.setTarget (b ? 1.0f : 0.0f);
    if (! animate) open.snap (open.target);
    resized();
    if (onWidthChanged) onWidthChanged();
}

juce::Rectangle<float> MeterPanel::getPanelBox() const
{
    // from just above the display's 0 dB line (room for the readouts) to just below -48 dB (the captions)
    auto r = getLocalBounds().toFloat().removeFromRight (getPanelWidth());
    if (dbToY)
        r = r.withTop (juce::jmax (0.0f, dbToY (0.0f) - (float) getY() - aboveZero))
             .withBottom (juce::jmin ((float) getHeight(), dbToY (-48.0f) - (float) getY() + belowBars));
    return r;
}

juce::Rectangle<float> MeterPanel::getTab() const
{
    const auto box = getPanelBox();
    return { box.getX() - 14.4f, box.getY() + 251.2f, 14.4f, 73.6f };
}

juce::Rectangle<float> MeterPanel::meterArea (int index) const
{
    const auto box = getPanelBox();
    return { box.getX() + firstMeter + meterStep * ((float) index - 0.5f), box.getY() + 8.0f, meterStep, box.getHeight() - 14.0f };
}

juce::Rectangle<float> MeterPanel::readingArea (int index) const
{
    // laid out for the open width, so the column slides out from under the edge instead of stretching
    const auto box = getPanelBox();
    const float centre = box.getX() + 0.5f * (dividerX + openWidth);
    return { centre - 0.5f * readingWidth, box.getY() - 1.6f + readingStep * (float) index, readingWidth, readingStep };
}

void MeterPanel::resized()
{
    const auto box = getPanelBox();
    penaltyButton.setBounds (juce::Rectangle<float> (box.getX() + 174.4f, box.getBottom() - 46.4f, 134.4f, 27.2f).toNearestInt());
    const float shown = (open.current - 0.93f) / 0.06f;   // appears once the panel is wide enough to hold it
    penaltyButton.setAlpha (juce::jlimit (0.0f, 1.0f, shown));
    penaltyButton.setVisible (shown > 0.0f);
}

void MeterPanel::updateLevel (Meter& m, const std::array<float, 2>& db, double dt, bool reduction)
{
    for (size_t c = 0; c < 2; ++c)
    {
        auto& b = m.bars[c];
        const float v = db[c];
        if (reduction)
        {
            // gain reduction: deeper = larger magnitude; falls back towards 0 at 30 dB/s
            b.level = v < b.level ? v : juce::jmin (0.0f, b.level + 30.0f * (float) dt);
            if (v <= b.hold) { b.hold = v; b.holdAge = 0.0; }
            else if ((b.holdAge += dt) > 1.5) b.hold = juce::jmin (0.0f, b.hold + 15.0f * (float) dt);
            m.maxDb = juce::jmin (m.maxDb, v);
        }
        else
        {
            b.level = v > b.level ? v : juce::jmax (-100.0f, b.level - 26.0f * (float) dt);
            if (v >= b.hold) { b.hold = v; b.holdAge = 0.0; }
            else if ((b.holdAge += dt) > 1.5) b.hold = juce::jmax (-100.0f, b.hold - 20.0f * (float) dt);
            m.maxDb = juce::jmax (m.maxDb, v);
            if (v > 0.0f) m.clipped = true;
        }
    }
}

bool MeterPanel::looksDifferent (Meter& m) const
{
    auto px = [] (float db) { return juce::roundToInt (juce::jlimit (-48.5f, 0.5f, db) * 20.0f); };   // half a px on a 2x screen
    const std::array<int, 6> now { px (m.bars[0].level), px (m.bars[1].level), px (m.bars[0].hold), px (m.bars[1].hold),
                                   juce::roundToInt (m.maxDb * 10.0f), m.clipped ? 1 : 0 };
    if (now == m.shown) return false;
    m.shown = now;
    return true;
}

/** Writes the readings anew when the measurement has moved, and repaints them when a digit has changed. */
void MeterPanel::refreshReadings()
{
    const auto& l = proc.getEngine().loudness;
    constexpr float none = dsp::LoudnessMeter::silence + 0.5f;
    const float tp = l.getTruePeakDb(), li = l.getIntegrated(), ls = l.getShortTerm(), range = l.getRange();
    std::array<int, 5> now {};
    for (size_t i = 0; const float v : { li, ls, tp, range, tp - li }) now[i++] = juce::roundToInt (v * 100.0f);
    if (now == measured && (tp > 0.0f) == shownReadings.over) return;
    measured = now;

    auto text = [] (bool known, float v) { return known ? juce::String (v, 1) : juce::String ("-"); };
    Readings fresh { { text (li > none, li), text (ls > none, ls), text (tp > none, tp), text (li > none, range), text (li > none && tp > none, tp - li) }, tp > 0.0f };
    if (fresh == shownReadings) return;
    shownReadings = std::move (fresh);
    repaintReadings();
}

void MeterPanel::repaintReadings()
{
    if (open.current > 0.01f) repaint (getPanelBox().withTrimmedLeft (dividerX + 2.0f).withHeight (readingStep * 5.0f).getSmallestIntegerContainer());
}

void MeterPanel::tick (double dt)
{
    auto toDb = [] (const st::MeterSource::Reading& r)
    {
        return std::array<float, 2> { juce::Decibels::gainToDecibels (r.peak[0], -100.0f), juce::Decibels::gainToDecibels (r.peak[1], -100.0f) };
    };
    updateLevel (in, toDb (proc.inputMeter.read()), dt, false);
    updateLevel (out, toDb (proc.outputMeter.read()), dt, false);
    const auto g = proc.getEngine().takeGainReduction();
    updateLevel (gr, { g[0], g[1] }, dt, true);

    const float before = open.current;
    if (open.tick (dt, 14.0f) || std::abs (open.current - before) > 1.0e-4f)
    {
        resized();
        if (onWidthChanged) onWidthChanged();
        repaint();
    }

    Meter* meters[] = { &in, &gr, &out };
    for (int i = 0; i < 3; ++i)
        if (looksDifferent (*meters[i])) repaint (meterArea (i).getSmallestIntegerContainer());

    refreshReadings();
    bool lit = false;
    for (int i = 0; i < 5; ++i)
    {
        readingLit[(size_t) i].setTarget (i == hoverReading ? 1.0f : 0.0f);
        lit |= readingLit[(size_t) i].tick (dt, 18.0f);
    }
    if (lit) repaintReadings();
    tabLit.setTarget (hoverTab ? 1.0f : 0.0f);
    if (tabLit.tick (dt, 18.0f)) repaint (getTab().expanded (2.0f).getSmallestIntegerContainer());
}

juce::String MeterPanel::heldText (const Meter& m, bool reduction)
{
    if (! reduction && m.maxDb <= -99.0f) return "-inf";
    return juce::String (! reduction || m.maxDb <= -0.05f ? m.maxDb : 0.0f, 1);
}

std::pair<float, float> MeterPanel::barsTopAndBottom (juce::Rectangle<float> area) const
{
    if (! dbToY) return { area.getY() + 25.6f, area.getBottom() - 42.0f };
    return { dbToY (0.0f) - (float) getY(), dbToY (-48.0f) - (float) getY() };
}

juce::Rectangle<float> MeterPanel::barAt (juce::Rectangle<float> area, int channel, float top, float bottom)
{
    return { area.getCentreX() - 7.2f + (float) channel * (barWidth + barGap), top, barWidth, bottom - top };
}

/** What stands still under the bars: caption, held maximum, the empty slots and the clip light. */
void MeterPanel::paintSlots (juce::Graphics& g, const Meter& m, juce::Rectangle<float> area, const juce::String& caption, bool reduction) const
{
    const auto& t = st::Theme::get();
    const auto [top, bottom] = barsTopAndBottom (area);
    g.setFont (st::fonts::semibold (11.6f));
    g.setColour (t.textFaint);
    g.drawText (caption, juce::Rectangle<float> (area.getX(), bottom + 6.0f, area.getWidth(), 16.0f), juce::Justification::centred, false);

    // the held maximum on top (red when an output went over)
    g.setColour (reduction ? style::grColour() : (m.maxDb > 0.0f ? t.danger : t.silkInk));
    g.drawText (heldText (m, reduction), juce::Rectangle<float> (area.getX(), top - 22.8f, area.getWidth(), 16.0f), juce::Justification::centred, false);

    g.setColour (juce::Colours::black.withAlpha (0.42f));
    for (int c = 0; c < 2; ++c) g.fillRoundedRectangle (barAt (area, c, top, bottom), barRadius);

    if (! reduction && m.clipped)
    {
        // the output clip light stays on until clicked
        const auto led = juce::Rectangle<float> (18.0f, 2.8f).withCentre ({ area.getCentreX(), top - 5.4f });
        g.setColour (t.danger.withAlpha (0.3f));
        g.fillRoundedRectangle (led.expanded (1.8f), 3.2f);
        g.setColour (t.danger);
        g.fillRoundedRectangle (led, 1.4f);
    }
}

void MeterPanel::paintBars (juce::Graphics& g, const Meter& m, juce::Rectangle<float> area, bool reduction) const
{
    if (! g.clipRegionIntersects (area.getSmallestIntegerContainer())) return;
    const auto& t = st::Theme::get();
    const auto [top, bottom] = barsTopAndBottom (area);
    auto yFor = [top = top, bottom = bottom] (float db) { return juce::jmap (juce::jlimit (-48.0f, 0.0f, db), -48.0f, 0.0f, bottom, top); };
    // a short rounded dash, a hair wider than the bar
    auto dash = [&] (juce::Rectangle<float> bar, float db, juce::Colour c)
    {
        g.setColour (c);
        g.fillRoundedRectangle (bar.getX() - 0.7f, yFor (db) - 0.8f, bar.getWidth() + 1.4f, 1.6f, 0.8f);
    };

    for (int c = 0; c < 2; ++c)
    {
        const auto bar = barAt (area, c, top, bottom);
        const auto& b = m.bars[(size_t) c];
        const float y = yFor (b.level);
        if (reduction)
        {
            if (y > top + 0.4f)
            {
                g.setColour (style::grColour());
                g.fillRoundedRectangle (bar.withBottom (y), juce::jmin (barRadius, 0.5f * (y - top)));
            }
            if (b.hold < -0.05f) dash (bar, b.hold, style::grColour());
        }
        else
        {
            if (y < bottom - 0.4f)
            {
                g.setGradientFill (juce::ColourGradient (style::waveTop().interpolatedWith (juce::Colours::white, 0.4f).withAlpha (0.9f), 0.0f, top,
                                                         style::waveBottom().withAlpha (0.4f), 0.0f, bottom, false));
                g.fillRoundedRectangle (bar.withTop (y), juce::jmin (barRadius, 0.5f * (bottom - y)));
            }
            if (b.hold > -47.5f) dash (bar, b.hold, b.hold > 0.0f ? t.danger : t.curve);
        }
    }
}

void MeterPanel::paintGlass (juce::Graphics& g)
{
    const auto box = getPanelBox();
    const auto area = box.expanded ((float) shadowReach).getSmallestIntegerContainer();
    const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (glass.isNull() || box != glassBox || std::abs (scale - glassScale) > 0.001f)
    {
        glassBox = box;
        glassScale = scale;
        glass = juce::Image (juce::Image::ARGB, juce::roundToInt ((float) area.getWidth() * scale), juce::roundToInt ((float) area.getHeight() * scale), true);
        juce::Graphics ig (glass);
        ig.addTransform (juce::AffineTransform::translation ((float) -area.getX(), (float) -area.getY()).scaled (scale));

        const auto& t = st::Theme::get();
        juce::Path outline;
        outline.addRoundedRectangle (box, corner);
        {
            juce::Graphics::ScopedSaveState s (ig);
            juce::Path outside;
            outside.addRectangle (area.toFloat());
            outside.addPath (outline);
            outside.setUsingNonZeroWinding (false);
            ig.reduceClipRegion (outside);
            st::paint::softShadow (ig, box.translated (0.0f, 4.0f), corner, 16.0f, 0.5f);
        }
        // smoke: a lighter top, darker towards the bottom
        juce::ColourGradient tint (t.bg4.withAlpha (0.42f), 0.0f, box.getY(), t.bg0.withAlpha (0.74f), 0.0f, box.getBottom(), false);
        tint.addColour (0.45, t.bg2.withAlpha (0.62f));
        ig.setGradientFill (tint);
        ig.fillPath (outline);
        ig.setColour (t.bg0.interpolatedWith (t.bg1, 0.5f).withAlpha (0.3f));
        ig.fillPath (outline);
        juce::ColourGradient edge (juce::Colours::white.withAlpha (0.3f), 0.0f, box.getY(), juce::Colours::white.withAlpha (0.14f), 0.0f, box.getBottom(), false);
        edge.addColour (0.3, juce::Colours::white.withAlpha (0.12f));
        ig.setGradientFill (edge);
        ig.drawRoundedRectangle (box.reduced (0.44f), corner - 0.44f, 0.88f);
    }
    g.setOpacity (1.0f);
    g.drawImageTransformed (glass, juce::AffineTransform::scale (1.0f / glassScale).translated (area.getPosition().toFloat()));
}

void MeterPanel::paintTab (juce::Graphics& g)
{
    // opens / closes the loudness section, on the panel's left edge
    const auto tab = getTab();
    const auto& t = st::Theme::get();
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (tab.withTrimmedLeft (-2.0f).expanded (0.0f, 2.0f).getSmallestIntegerContainer());
    juce::Path p;
    p.addRoundedRectangle (tab.getX(), tab.getY(), tab.getWidth() + 10.0f, tab.getHeight(), 7.2f, 7.2f, true, false, true, false);
    g.setColour (chipFill().brighter (0.1f * tabLit).withAlpha (0.9f));
    g.fillPath (p);
    g.setColour (juce::Colours::white.withAlpha (0.1f + 0.1f * tabLit));
    g.strokePath (p, juce::PathStrokeType (0.8f));
    st::icons::draw (g, isLoudnessOpen() ? st::icons::Icon::chevronRight : st::icons::Icon::chevronLeft,
                     juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ tab.getX() + 8.8f, tab.getCentreY() }), t.silkInkQuiet.interpolatedWith (t.text, tabLit), 1.3f);
}

void MeterPanel::paintReadings (juce::Graphics& g) const
{
    const float a = open.current;
    const auto box = getPanelBox();
    const auto& t = st::Theme::get();
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (box.reduced (1.0f).toNearestInt());

    const float divX = box.getX() + dividerX;
    st::paint::fadedLine (g, { divX, box.getY() + 14.0f }, { divX, box.getBottom() - 14.0f }, juce::Colours::white.withAlpha (0.08f * a), 0.8f, 0.12f);

    for (int i = 0; i < 5; ++i)
    {
        const auto r = readingArea (i);
        if (readingLit[(size_t) i] > 0.01f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.05f * a * readingLit[(size_t) i]));
            g.fillRoundedRectangle (r.withTrimmedTop (32.0f).withTrimmedBottom (4.0f), 9.0f);
        }
        g.setFont (st::fonts::medium (12.1f));
        g.setColour (t.textDim.withAlpha (a));
        g.drawText (readingNames[i], r.withTrimmedTop (39.4f).withHeight (16.0f), juce::Justification::centred, false);
        g.setFont (st::fonts::semibold (23.2f));
        g.setColour ((i == 2 && shownReadings.over ? t.danger : t.text).withAlpha (a));
        g.drawText (shownReadings.text[(size_t) i], r.withTrimmedTop (53.0f).withHeight (28.0f), juce::Justification::centred, false);
        if (i < 4)
            st::paint::fadedLine (g, { r.getCentreX() - 60.0f, r.getBottom() }, { r.getCentreX() + 60.0f, r.getBottom() },
                                  juce::Colours::white.withAlpha (0.07f * a), 0.8f, 0.15f);
    }
}

void MeterPanel::paint (juce::Graphics& g)
{
    // (a picture is only looked at where it is seen: it may be about to change)
    const auto box = getPanelBox();
    if (const auto area = getTab().expanded (2.0f).getSmallestIntegerContainer(); g.clipRegionIntersects (area))
        stillTab.draw (g, *this, area, { getTab(), tabLit.current, isLoudnessOpen() }, [this] (juce::Graphics& to) { paintTab (to); });
    paintGlass (g);

    if (const auto area = meterArea (0).getUnion (meterArea (2)).getSmallestIntegerContainer(); g.clipRegionIntersects (area))
    {
        const MetersState state { box, { heldText (in, false), heldText (gr, true), heldText (out, false) },
                                  { in.maxDb > 0.0f, false, out.maxDb > 0.0f }, { in.clipped, false, out.clipped } };
        stillMeters.draw (g, *this, area, state, [this] (juce::Graphics& to)
        {
            paintSlots (to, in, meterArea (0), "In", false);
            paintSlots (to, gr, meterArea (1), "GR", true);
            paintSlots (to, out, meterArea (2), "Out", false);
        });
        paintBars (g, in, meterArea (0), false);
        paintBars (g, gr, meterArea (1), true);
        paintBars (g, out, meterArea (2), false);
    }

    if (const auto area = box.withTrimmedLeft (dividerX - 1.0f).getSmallestIntegerContainer(); open.current > 0.01f && g.clipRegionIntersects (area))
    {
        ReadingsState state { box, open.current, shownReadings, {} };
        for (size_t i = 0; i < 5; ++i) state.lit[i] = readingLit[i].current;
        stillReadings.draw (g, *this, area, state, [this] (juce::Graphics& to) { paintReadings (to); });
    }
}

bool MeterPanel::hitTest (int x, int y)
{
    const juce::Point<float> p ((float) x, (float) y);
    return getPanelBox().contains (p) || getTab().contains (p);
}

void MeterPanel::mouseMove (const juce::MouseEvent& e)
{
    const bool tab = getTab().contains (e.position);
    int reading = -1;
    if (open.current > 0.9f)
        for (int i = 0; i < 5; ++i) if (readingArea (i).contains (e.position)) reading = i;
    if (tab != hoverTab || reading != hoverReading) { hoverTab = tab; hoverReading = reading; }   // tick() eases to it

    juce::String tip;
    if (tab) tip = isLoudnessOpen() ? "Hide the loudness readings" : "Show the loudness readings";
    else if (reading >= 0) tip = readingTips[reading];
    else if (meterArea (0).contains (e.position)) tip = "In: peak level after the input gain (the number is the highest peak). Click to reset.";
    else if (meterArea (1).contains (e.position)) tip = "GR: gain reduction per channel, the dashes mark the deepest recent reduction. Click to reset.";
    else if (meterArea (2).contains (e.position)) tip = "Out: the final output peak; the red light stays on after an over until you click.";
    setTooltip (tip);
    setMouseCursor (tab || reading >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void MeterPanel::mouseExit (const juce::MouseEvent&)
{
    hoverTab = false;
    hoverReading = -1;
}

void MeterPanel::mouseDown (const juce::MouseEvent& e)
{
    if (getTab().contains (e.position)) { setLoudnessOpen (! isLoudnessOpen()); return; }
    for (int i = 0; i < 3; ++i)
        if (meterArea (i).contains (e.position))
        {
            auto& m = i == 0 ? in : (i == 1 ? gr : out);
            m.maxDb = i == 1 ? 0.0f : -100.0f;
            m.clipped = false;
            for (auto& b : m.bars) b.hold = i == 1 ? 0.0f : -100.0f;
            repaint();
            return;
        }
    if (open.current > 0.9f)
        for (int i = 0; i < 5; ++i)
            if (readingArea (i).contains (e.position)) { proc.resetLoudness(); repaint(); return; }
}

} // namespace stmaster
