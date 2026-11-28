#include "Meters.h"

namespace stmaster
{

namespace
{
    const char* readingNames[] = { "LUFS-I", "LUFS-S", "TRUE PEAK", "RANGE LU", "DYNAMICS DB" };
    const char* readingTips[] = {
        "Integrated loudness of everything played since the last reset (what streaming services judge). Click to reset.",
        "Short-term loudness: the last 3 seconds. Click to reset all readings.",
        "Highest true (inter-sample) peak since the reset, in dBTP. Click to reset.",
        "Loudness range: how much the loudness moves between quiet and loud parts (LU). Click to reset.",
        "True peak minus integrated loudness: lower = denser, higher = more open and punchy. Click to reset." };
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
    {
        const float top = dbToY (0.0f) - (float) getY() - 40.0f, bottom = dbToY (-48.0f) - (float) getY() + 34.0f;
        r = r.withTop (juce::jmax (0.0f, top)).withBottom (juce::jmin ((float) getHeight(), bottom));
    }
    return r;
}

juce::Rectangle<float> MeterPanel::getTab() const
{
    const auto box = getPanelBox();
    const float y0 = dbToY ? dbToY (-25.5f) : box.getCentreY() - 40.0f, y1 = dbToY ? dbToY (-34.5f) : box.getCentreY() + 40.0f;
    return { box.getX() - 15.0f, y0 - (float) getY(), 16.0f, y1 - y0 };
}

juce::Rectangle<float> MeterPanel::meterArea (int index) const
{
    const auto box = getPanelBox();
    const float w = 36.0f, gap = 6.0f, x0 = box.getX() + 12.0f;
    return { x0 + (float) index * (w + gap), box.getY() + 8.0f, w, box.getHeight() - 14.0f };
}

juce::Rectangle<float> MeterPanel::readingArea (int index) const
{
    const auto box = getPanelBox();
    auto col = juce::Rectangle<float> (box.getX() + metersWidth + 4.0f, box.getY() + 22.0f, loudnessWidth - 18.0f, box.getHeight() - 84.0f);
    const float h = col.getHeight() / 5.0f;
    return col.withHeight (h).translated (0.0f, h * (float) index);
}

void MeterPanel::resized()
{
    const auto box = getPanelBox();
    const float a = open.current;
    penaltyButton.setBounds (juce::Rectangle<float> (box.getX() + metersWidth + 14.0f, box.getBottom() - 46.0f, loudnessWidth - 38.0f, 30.0f).toNearestInt());
    penaltyButton.setAlpha (juce::jlimit (0.0f, 1.0f, (a - 0.5f) * 2.0f));
    penaltyButton.setVisible (a > 0.5f);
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
    }
    repaint();
}

void MeterPanel::paintMeter (juce::Graphics& g, const Meter& m, juce::Rectangle<float> area, const juce::String& caption, bool reduction)
{
    const auto& t = st::Theme::get();
    const float top = dbToY ? dbToY (0.0f) - (float) getY() : area.getY() + 26.0f;
    const float bottom = dbToY ? dbToY (-48.0f) - (float) getY() : area.getBottom() - 22.0f;
    auto readout = juce::Rectangle<float> (area.getX(), top - 30.0f, area.getWidth(), 18.0f);
    auto cap = juce::Rectangle<float> (area.getX(), bottom + 8.0f, area.getWidth(), 16.0f);
    st::paint::caption (g, caption, cap, t.textDim, juce::Justification::centred, 10.5f);

    // the held maximum on top (red when an output went over)
    const float shown = reduction ? (m.maxDb <= -0.05f ? m.maxDb : 0.0f) : m.maxDb;
    g.setFont (st::fonts::semibold (12.5f));
    g.setColour (! reduction && m.maxDb > 0.0f ? t.danger : t.text.withAlpha (0.92f));
    g.drawText (! reduction && m.maxDb <= -99.0f ? juce::String ("-inf") : juce::String (shown, 1), readout.expanded (6.0f, 0.0f),
                juce::Justification::centred, false);

    auto bars = juce::Rectangle<float> (area.getX(), top, area.getWidth(), bottom - top);
    const float bw = 7.0f, gap = 3.0f;
    const float x0 = bars.getCentreX() - bw - gap * 0.5f;
    auto yFor = [&] (float db) { return juce::jmap (juce::jlimit (-48.0f, 0.0f, db), -48.0f, 0.0f, bars.getBottom(), bars.getY()); };

    for (int c = 0; c < 2; ++c)
    {
        auto bar = juce::Rectangle<float> (x0 + (float) c * (bw + gap), bars.getY(), bw, bars.getHeight());
        g.setColour (t.bg0.withAlpha (0.75f));
        g.fillRoundedRectangle (bar, 3.5f);
        const auto& b = m.bars[(size_t) c];
        if (reduction)
        {
            const float y = yFor (b.level);
            if (y > bar.getY() + 0.5f)
            {
                juce::ColourGradient grad (style::grColour(), 0.0f, bar.getY(), style::grColour2(), 0.0f, yFor (-12.0f), false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (bar.withBottom (y), 3.5f);
            }
            if (b.hold < -0.05f)
            {
                g.setColour (t.text.withAlpha (0.9f));
                g.fillRect (bar.getX(), yFor (b.hold) - 1.0f, bw, 2.0f);
            }
        }
        else
        {
            const float y = yFor (b.level);
            if (y < bar.getBottom() - 0.5f)
            {
                juce::ColourGradient grad (style::waveBottom(), 0.0f, bar.getBottom(), style::waveTop(), 0.0f, bar.getY(), false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (bar.withTop (y), 3.5f);
            }
            if (b.hold > -47.5f)
            {
                g.setColour (b.hold > 0.0f ? t.danger : t.text.withAlpha (0.9f));
                g.fillRect (bar.getX(), yFor (b.hold) - 1.0f, bw, 2.0f);
            }
        }
    }
    if (! reduction && m.clipped)
    {
        // the output clip light stays on until clicked
        const auto led = juce::Rectangle<float> (bars.getWidth() - 12.0f, 4.0f).withCentre ({ bars.getCentreX(), bars.getY() - 7.0f });
        g.setColour (t.danger.withAlpha (0.35f));
        g.fillRoundedRectangle (led.expanded (2.0f), 3.0f);
        g.setColour (t.danger);
        g.fillRoundedRectangle (led, 2.0f);
    }
}

void MeterPanel::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto box = getPanelBox();

    // the tab that opens / closes the loudness section, on the panel's left edge
    {
        const auto tab = getTab();
        juce::Path p;
        p.addRoundedRectangle (tab.getX(), tab.getY(), tab.getWidth() + 10.0f, tab.getHeight(), 7.0f, 7.0f, true, false, true, false);
        g.setColour (st::Theme::get().glassPanel.withMultipliedAlpha (hoverTab ? 1.0f : 0.85f));
        g.fillPath (p);
        g.setColour (juce::Colours::white.withAlpha (hoverTab ? 0.16f : 0.08f));
        g.strokePath (p, juce::PathStrokeType (1.0f));
        st::icons::draw (g, isLoudnessOpen() ? st::icons::Icon::chevronRight : st::icons::Icon::chevronLeft,
                         tab.withSizeKeepingCentre (14.0f, 14.0f).translated (1.0f, 0.0f), hoverTab ? t.text : t.textDim, 1.6f);
    }

    style::paintGlass (g, box, 14.0f);

    paintMeter (g, in, meterArea (0), "IN", false);
    paintMeter (g, gr, meterArea (1), "GR", true);
    paintMeter (g, out, meterArea (2), "OUT", false);

    const float a = open.current;
    if (a > 0.01f)
    {
        g.saveState();
        g.reduceClipRegion (box.reduced (1.0f).toNearestInt());
        const float divX = box.getX() + metersWidth - 2.0f;
        st::paint::fadedLine (g, { divX, box.getY() + 14.0f }, { divX, box.getBottom() - 14.0f }, juce::Colours::white.withAlpha (0.08f * a), 1.0f, 0.2f);

        const auto& l = proc.getEngine().loudness;
        auto fmt = [] (float v, int dec) { return v <= dsp::LoudnessMeter::silence + 0.5f ? juce::String ("-") : juce::String (v, dec); };
        const float tp = l.getTruePeakDb(), li = l.getIntegrated();
        const juce::String values[] = { fmt (li, 1), fmt (l.getShortTerm(), 1), fmt (tp, 1),
                                        li <= dsp::LoudnessMeter::silence + 0.5f ? juce::String ("-") : juce::String (l.getRange(), 1),
                                        (li <= dsp::LoudnessMeter::silence + 0.5f || tp <= dsp::LoudnessMeter::silence + 0.5f) ? juce::String ("-") : juce::String (tp - li, 1) };
        for (int i = 0; i < 5; ++i)
        {
            const auto r = readingArea (i);
            if (i == hoverReading)
            {
                g.setColour (juce::Colours::white.withAlpha (0.05f * a));
                g.fillRoundedRectangle (r.reduced (4.0f, 4.0f), 8.0f);
            }
            auto rr = r.reduced (8.0f, 0.0f);
            auto capRow = rr.removeFromTop (rr.getHeight() * 0.42f);
            st::paint::caption (g, readingNames[i], capRow.withTrimmedTop (capRow.getHeight() - 16.0f), t.textDim.withAlpha (a), juce::Justification::centred, 10.5f);
            g.setFont (st::fonts::semibold (24.0f));
            g.setColour ((i == 2 && tp > 0.0f ? t.danger : t.text).withAlpha (a));
            g.drawText (values[i], rr.withHeight (30.0f), juce::Justification::centred, false);
            if (i < 4)
                st::paint::fadedLine (g, { r.getX() + 10.0f, r.getBottom() }, { r.getRight() - 10.0f, r.getBottom() },
                                      juce::Colours::white.withAlpha (0.07f * a), 1.0f, 0.3f);
        }
        g.restoreState();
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
    if (tab != hoverTab || reading != hoverReading) { hoverTab = tab; hoverReading = reading; repaint(); }

    juce::String tip;
    if (tab) tip = isLoudnessOpen() ? "Hide the loudness readings" : "Show the loudness readings";
    else if (reading >= 0) tip = readingTips[reading];
    else if (meterArea (0).contains (e.position)) tip = "IN: peak level after the input gain (the number is the highest peak). Click to reset.";
    else if (meterArea (1).contains (e.position)) tip = "GR: gain reduction per channel, white ticks mark the deepest recent reduction. Click to reset.";
    else if (meterArea (2).contains (e.position)) tip = "OUT: the final output peak; the red light stays on after an over until you click.";
    setTooltip (tip);
    setMouseCursor (tab || reading >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void MeterPanel::mouseExit (const juce::MouseEvent&)
{
    hoverTab = false;
    hoverReading = -1;
    repaint();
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
