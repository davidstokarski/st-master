#include "Display.h"

namespace stmaster
{

namespace
{
    float raw (const StMasterProcessor& p, const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }
}

//==============================================================================
WaveDisplay::WaveDisplay (StMasterProcessor& p) : proc (p), reader (p.getEngine().history, 4096, 0.0f)
{
    setTooltip ("Your input, scrolling: violet below the threshold, dark above it; red from the top = gain reduction. "
                "Drag the threshold line or its readout.");
    setInterceptsMouseClicks (true, true);
}

WaveDisplay::~WaveDisplay() = default;

float WaveDisplay::threshold() const { return raw (proc, ids::threshold); }

juce::Rectangle<float> WaveDisplay::getPlot() const
{
    auto r = getLocalBounds().toFloat();
    return { 0.0f, 52.0f, plotRight, r.getHeight() - 52.0f - 40.0f };
}

float WaveDisplay::dbToY (float db) const
{
    const auto r = getPlot();
    return juce::jmap (juce::jlimit (-dbRange, 0.0f, db), -dbRange, 0.0f, r.getBottom(), r.getY());
}

juce::Rectangle<float> WaveDisplay::readoutBounds() const
{
    return juce::Rectangle<float> (14.0f, dbToY (threshold()) - 14.0f, 74.0f, 28.0f);
}

juce::Rectangle<float> WaveDisplay::deltaBounds() const
{
    const auto r = readoutBounds();
    return juce::Rectangle<float> (r.getRight() + 6.0f, r.getY() + 1.0f, 26.0f, 26.0f);
}

bool WaveDisplay::overLine (juce::Point<float> p) const
{
    if (readoutBounds().expanded (4.0f).contains (p)) return true;
    const auto r = getPlot();
    return p.x < r.getRight() && std::abs (p.y - dbToY (threshold())) < 5.0f;
}

void WaveDisplay::tick (double dt)
{
    reader.update();
    const double before = scroll.getPosition();
    const double pos = scroll.update (dt, reader.end(), reader.getFrameRate());
    const bool hovering = hoverReadout || hoverLine || dragging || deltaHeld;
    hoverFade.setTarget (hovering ? 1.0f : 0.0f);
    const bool fading = hoverFade.tick (dt, 12.0f);
    if (std::abs (pos - before) > 1.0e-3 || fading || dragging) repaint();
}

void WaveDisplay::paint (juce::Graphics& g) { paintScene (g); }

void WaveDisplay::paintScene (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getPlot();
    const float thY = dbToY (threshold());

    // ---- grid: faint lines at the scale marks, labels on the right edge of the plot
    static constexpr float marks[] = { 0.0f, -3.0f, -6.0f, -12.0f, -18.0f, -24.0f, -36.0f, -48.0f };
    for (float db : marks)
    {
        const float y = dbToY (db);
        if (db < 0.0f && db > -48.0f)
            st::paint::fadedLine (g, { r.getX(), y }, { r.getRight() - 50.0f, y }, juce::Colours::white.withAlpha (0.035f), 1.0f, 0.12f);
        const auto label = juce::Rectangle<float> (r.getRight() - 50.0f, y - 8.0f, 46.0f, 16.0f);
        g.setFont (st::fonts::medium (11.0f));
        g.setColour (t.textDim.withAlpha (0.9f));
        const juce::String num = db == 0.0f ? juce::String ("0") : juce::String ((int) db);
        const float uw = st::fonts::stringWidth (st::fonts::medium (11.0f), " dB");
        g.drawText (num, label.withTrimmedRight (uw), juce::Justification::centredRight, false);
        g.setColour (t.textFaint);
        g.drawText (" dB", label.withTrimmedLeft (label.getWidth() - uw), juce::Justification::centredLeft, false);
    }

    // ---- the history, bucketed on absolute frame indices so nothing shimmers as it scrolls
    const double frameRate = juce::jmax (1.0, reader.getFrameRate());
    const double fpp = frameRate / pixelsPerSecond;                  // frames per pixel
    const int bucket = juce::jmax (1, (int) std::round (fpp * 1.5)); // ~1.5 px per point
    const double pos = scroll.getPosition();
    const float right = r.getRight() - 54.0f, left = r.getX();
    auto xFor = [&] (double frame) { return (float) (right - (pos - frame) / fpp); };

    const uint32_t oldest = reader.begin(), newest = reader.end();
    const double firstFrame = pos - (right - left + 8.0) * fpp;
    const int64_t kFrom = (int64_t) std::floor (juce::jmax ((double) oldest, firstFrame) / bucket);
    const int64_t kTo = (int64_t) std::floor (juce::jmin ((double) newest - 1.0, pos) / bucket);

    struct Pt { float x, inDb, grDb; };
    std::vector<Pt> pts;
    pts.reserve ((size_t) juce::jmax ((int64_t) 0, kTo - kFrom + 1));
    for (int64_t k = kFrom; k <= kTo; ++k)
    {
        float in = -120.0f, gr = 0.0f;
        for (int64_t f = k * bucket; f < (k + 1) * bucket; ++f)
        {
            if (f < (int64_t) oldest || f >= (int64_t) newest) continue;
            const auto& fr = reader.at ((uint32_t) f);
            in = juce::jmax (in, fr.inDb);
            gr = juce::jmin (gr, fr.grDb);
        }
        pts.push_back ({ xFor ((double) k * bucket + bucket * 0.5), in, gr });
    }

    if (pts.size() > 1)
    {
        juce::Path fill, line;
        const float bottom = (float) getHeight();   // under -48 dB the body runs on to the footer
        fill.startNewSubPath (pts.front().x, bottom);
        for (size_t i = 0; i < pts.size(); ++i)
        {
            const float y = dbToY (pts[i].inDb);
            fill.lineTo (pts[i].x, y);
            if (i == 0) line.startNewSubPath (pts[i].x, y); else line.lineTo (pts[i].x, y);
        }
        fill.lineTo (pts.back().x, bottom);
        fill.closeSubPath();

        g.saveState();
        g.reduceClipRegion (juce::Rectangle<float> (left, r.getY() - 2.0f, right - left, (float) getHeight() - r.getY() + 2.0f).toNearestInt());

        // below the threshold: the violet body
        {
            g.saveState();
            g.reduceClipRegion (juce::Rectangle<float> (left, thY, right - left, bottom - thY).toNearestInt());
            juce::ColourGradient body (style::waveTop().withAlpha (0.92f), 0.0f, thY, style::waveBottom().withAlpha (0.35f), 0.0f, (float) getHeight(), false);
            body.addColour (0.35, style::waveTop().interpolatedWith (style::waveBottom(), 0.45f).withAlpha (0.78f));
            g.setGradientFill (body);
            g.fillPath (fill);
            g.setColour (style::waveTop().withAlpha (0.9f));
            g.strokePath (line, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.restoreState();
        }
        // above it: dark, with a pale outline
        {
            g.saveState();
            g.reduceClipRegion (juce::Rectangle<float> (left, r.getY() - 2.0f, right - left, thY - r.getY() + 2.0f).toNearestInt());
            g.setColour (t.bg0.withAlpha (0.82f));
            g.fillPath (fill);
            g.setColour (t.text.withAlpha (0.78f));
            g.strokePath (line, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.restoreState();
        }

        // gain reduction hanging from the top (same dB scale), red turning orange where it's deep
        {
            juce::Path gr;
            const float top = dbToY (0.0f);
            gr.startNewSubPath (pts.front().x, top);
            for (const auto& p : pts) gr.lineTo (p.x, dbToY (p.grDb));   // depth on the same dB scale, from the top
            gr.lineTo (pts.back().x, top);
            gr.closeSubPath();
            juce::ColourGradient grad (style::grColour().withAlpha (0.92f), 0.0f, top, style::grColour2().withAlpha (0.95f), 0.0f, dbToY (-12.0f), false);
            g.setGradientFill (grad);
            g.fillPath (gr);
            st::paint::fadedLine (g, { left, top }, { right, top }, style::grColour().withAlpha (0.55f), 1.0f, 0.1f);
        }
        g.restoreState();

        // the left edge: data fades in instead of starting abruptly
        g.setGradientFill (juce::ColourGradient (t.bg0.withAlpha (0.9f), left, 0.0f, t.bg0.withAlpha (0.0f), left + 60.0f, 0.0f, false));
        g.fillRect (juce::Rectangle<float> (left, r.getY() - 2.0f, 60.0f, (float) getHeight() - r.getY() + 2.0f));

        // labels: the deepest reduction in each fixed stretch (anchored to absolute buckets, so they scroll along)
        const int64_t group = juce::jmax ((int64_t) 1, (int64_t) std::round (110.0 / (bucket / fpp)));
        for (int64_t gStart = (kFrom / group) * group; gStart <= kTo; gStart += group)
        {
            float deepest = -0.25f;
            float x = 0.0f;
            for (int64_t k = juce::jmax (gStart, kFrom); k < juce::jmin (gStart + group, kTo + 1); ++k)
            {
                const auto& p = pts[(size_t) (k - kFrom)];
                if (p.grDb < deepest) { deepest = p.grDb; x = p.x; }
            }
            if (deepest >= -0.25f || x < left + 70.0f || x > right - 24.0f) continue;
            const auto text = juce::String (deepest, 1);
            const float w = st::fonts::stringWidth (st::fonts::semibold (10.5f), text) + 12.0f;
            auto pill = juce::Rectangle<float> (w, 16.0f).withCentre ({ x, thY + 16.0f });
            g.setColour (t.text.withAlpha (0.86f));
            g.fillRoundedRectangle (pill, 8.0f);
            g.setColour (t.bg0);
            g.setFont (st::fonts::semibold (10.5f));
            g.drawText (text, pill, juce::Justification::centred, false);
            juce::Path tip;
            tip.addTriangle (x - 3.5f, pill.getY() + 0.5f, x + 3.5f, pill.getY() + 0.5f, x, pill.getY() - 3.5f);
            g.setColour (t.text.withAlpha (0.86f));
            g.fillPath (tip);
        }
    }

    // ---- threshold: dotted gold line, readout on the left, Delta beside it
    {
        const float h = hoverFade.current;
        const auto rb = readoutBounds();
        const auto gold = style::thresholdColour();
        const float dots[] = { 1.6f, 3.4f };
        g.setColour (gold.withAlpha (0.75f + 0.25f * h));
        g.drawDashedLine ({ rb.getRight() + (h > 0.01f || deltaHeld ? 38.0f : 6.0f), thY, right - 30.0f, thY }, dots, 2, 1.6f + 0.4f * h);
        st::paint::fadedLine (g, { right - 30.0f, thY }, { right + 4.0f, thY }, gold.withAlpha (0.6f), 1.6f, 0.9f);

        // readout pill (grey hardware face, value in it)
        st::paint::greyButton (g, rb, rb.getHeight() * 0.5f, h > 0.5f, dragging, false);
        g.setFont (st::fonts::semibold (13.5f));
        g.setColour (t.text);
        if (entry == nullptr)
            g.drawText (st::params::formatDb (threshold(), 2, false, false), rb, juce::Justification::centred, false);

        const bool deltaOn = raw (proc, ids::delta) > 0.5f;
        const float da = juce::jmax (h, deltaOn ? 1.0f : 0.0f);
        if (da > 0.01f)
        {
            const auto db = deltaBounds();
            g.saveState();
            g.setOpacity (da);
            if (deltaOn)
            {
                g.setColour (t.accent.withAlpha (0.9f));
                g.fillEllipse (db);
            }
            else
                st::paint::greyButton (g, db, db.getHeight() * 0.5f, hoverDelta, false, false);
            g.restoreState();
            st::icons::draw (g, st::icons::Icon::headphones, db.reduced (5.5f), (deltaOn ? t.text : t.textDim).withAlpha (da), 1.5f);
        }
        if (deltaOn)
        {
            g.setFont (st::fonts::caption (10.0f));
            g.setColour (t.accent2.withAlpha (0.95f));
            g.drawText ("DELTA: ONLY WHAT IS REMOVED", juce::Rectangle<float> (deltaBounds().getRight() + 8.0f, thY - 22.0f, 260.0f, 14.0f),
                        juce::Justification::centredLeft, false);
        }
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
                           : juce::String ("Your input, scrolling: violet below the threshold, dark above it; red from the top = gain reduction.")));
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
    entry->setFont (st::fonts::semibold (13.5f));
    entry->setColour (juce::TextEditor::backgroundColourId, st::Theme::get().bg0);
    entry->setColour (juce::TextEditor::textColourId, st::Theme::get().text);
    entry->setColour (juce::TextEditor::outlineColourId, st::Theme::get().accent.withAlpha (0.6f));
    entry->setColour (juce::TextEditor::focusedOutlineColourId, st::Theme::get().accent);
    entry->setText (juce::String (threshold(), 2), false);
    entry->selectAll();
    addAndMakeVisible (*entry);
    entry->setBounds (readoutBounds().reduced (2.0f).toNearestInt());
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
