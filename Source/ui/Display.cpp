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
    constexpr float scaleInset = 2.4f;                           // the dB numbers end this far from the plot's right end
    constexpr float lineStart = 156.0f;                          // the threshold line begins beside the Delta button
    constexpr float dipsApart = 43.0f;                           // the numbers under the line are at least this far apart

    float clamp01 (float v) noexcept { return juce::jmin (1.0f, juce::jmax (0.0f, v)); }

    /** Warm white a little lighter: lines and names on the dark display. */
    juce::Colour accentInk (float white) { return style::thresholdColour().interpolatedWith (juce::Colours::white, white); }
    /** Fill of the small dark things that lie on the display. */
    juce::Colour chipFill() { const auto& t = st::Theme::get(); return t.bg1.interpolatedWith (t.bg2, 0.6f); }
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

WaveDisplay::~WaveDisplay()
{
    // the window can close with the mouse button down
    letGoOfDelta (deltaWasOn);
    endThresholdDrag();
}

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
    return juce::Rectangle<float> (89.6f, dbToY (threshold()) - 10.4f, 60.0f, 20.8f);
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
    const int arrived = juce::jmin (reader.update(), reader.size());
    const float rangeDb = ((float) getHeight() - floorFromBottom - plotTop) * dbRange / plotHeight;   // the levels have faded out there
    for (int ago = 0; ago < arrived; ++ago)
        if (WaveRaster::shows (reader.get (ago), rangeDb)) { lastShown = (juce::int64) reader.end() - 1 - ago; break; }
    const double before = scroll.getPosition();
    const double pos = scroll.update (dt, reader.end(), reader.getFrameRate());
    const bool hovering = hoverReadout || hoverLine || dragging || deltaHeld;
    hoverFade.setTarget (hovering ? 1.0f : 0.0f);
    deltaHoverFade.setTarget (hoverDelta || deltaHeld ? 1.0f : 0.0f);
    deltaOnFade.setTarget (deltaOn() ? 1.0f : 0.0f);
    // an empty history looks the same wherever it is: in silence the display rests
    const bool scrolls = lastShown >= 0 && (double) lastShown > before - ((double) liveX() + 40.0) * framesPerPixel();
    bool changed = (scrolls && std::abs (pos - before) > 1.0e-3) || dragging;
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

juce::Rectangle<int> WaveDisplay::thresholdArea() const
{
    return juce::Rectangle<float> (0.0f, dbToY (threshold()) - 30.0f, liveX(), 60.0f).getSmallestIntegerContainer();
}

void WaveDisplay::paint (juce::Graphics& g)
{
    updateRaster();
    raster.draw (g, *this);
    if (g.getClipBounds().getRight() > (int) std::ceil (liveX()) + 1)
        stillScale.draw (g, *this, getLocalBounds().withLeft ((int) liveX()).withRight ((int) std::ceil (plotRight)), plotRight, [this] (juce::Graphics& to) { paintScale (to); });
    paintDips (g);
    if (const auto area = thresholdArea(); g.clipRegionIntersects (area))
        stillThreshold.draw (g, *this, area, { threshold(), liveX(), hoverFade.current, deltaHoverFade.current, deltaOnFade.current, entry == nullptr ? 0.0f : 1.0f },
                             [this] (juce::Graphics& to) { paintThreshold (to); paintReadout (to); });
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
    const std::array<double, 3> wanted { scroll.getPosition(), (double) reader.end(), (double) liveX() };
    if (wanted == dipsFor) return;      // the glass panes ask too
    dipsFor = wanted;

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

float WaveDisplay::pillWidth (const juce::String& text)
{
    auto& width = pillWidths[text];
    if (width <= 0.0f) width = juce::jmax (27.2f, st::fonts::stringWidth (st::fonts::semibold (10.65f), text) + 8.0f);
    return width;
}

void WaveDisplay::paintDips (juce::Graphics& g)
{
    findDips();
    const auto& t = st::Theme::get();
    const float y = dbToY (threshold()) + 16.0f, right = liveX();
    g.setFont (st::fonts::semibold (10.65f));
    const auto ink = style::grColour().interpolatedWith (juce::Colours::white, 0.45f);
    for (const auto& d : dips)
    {
        const float a = juce::jmin (clamp01 ((d.x - lineStart + 8.0f) / 16.0f), clamp01 ((right - dipsApart + 12.0f - d.x) / 12.0f));
        if (a <= 0.0f) continue;
        const auto text = juce::String (d.db, 1);
        const auto pill = juce::Rectangle<float> (pillWidth (text), 14.4f).withCentre ({ d.x, y });
        g.setColour (t.bg1.withAlpha (0.62f * a));
        g.fillRoundedRectangle (pill, 7.2f);
        g.setColour (ink.withAlpha (a));
        g.drawText (text, pill, juce::Justification::centred, false);
    }
}

void WaveDisplay::paintThreshold (juce::Graphics& g) const
{
    const float y = dbToY (threshold()), lit = hoverFade.current, right = liveX();
    const auto ink = accentInk (0.25f).withAlpha (0.8f + 0.2f * lit);
    juce::ColourGradient fade (ink.withAlpha (0.0f), lineStart, 0.0f, ink.withAlpha (0.0f), right, 0.0f, false);
    const float length = juce::jmax (1.0f, right - lineStart);
    fade.addColour (juce::jmin (0.4, 14.0 / (double) length), ink);
    fade.addColour (juce::jmax (0.6, 1.0 - (double) (WaveRaster::rightFade / length)), ink);
    g.setGradientFill (fade);
    const float thick = 1.2f + 0.3f * lit;
    g.fillRect (juce::Rectangle<float> (lineStart, y - 0.5f * thick, length, thick));
}

void WaveDisplay::paintReadout (juce::Graphics& g) const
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
    const auto ink = t.silkInkQuiet.interpolatedWith (t.text, juce::jmax (over, 0.5f * lit)).interpolatedWith (t.bg0, on);
    st::icons::draw (g, st::icons::Icon::headphones, juce::Rectangle<float> (13.2f, 13.2f).withCentre ({ d.getX() + 14.6f, d.getCentreY() }), ink, 1.3f);
    g.setFont (st::fonts::semibold (12.0f));
    g.setColour (ink);
    g.drawText ("Delta", d.withTrimmedLeft (25.6f), juce::Justification::centredLeft, false);
    if (on > 0.01f)
    {
        const auto font = st::fonts::semibold (10.65f);
        const juce::String text ("Only what is removed");
        const auto chip = juce::Rectangle<float> (lineStart, r.getCentreY() - 22.0f, st::fonts::stringWidth (font, text) + 12.0f, 14.4f);
        g.setColour (t.bg1.withAlpha (0.62f * on));
        g.fillRoundedRectangle (chip, 7.2f);
        g.setFont (font);
        g.setColour (accentInk (0.2f).withAlpha (on));
        g.drawText (text, chip, juce::Justification::centred, false);
    }
}

//==============================================================================
/** Whether the wheel is on the line: once it turns it, as long as the pointer rests, although the line moves away from there. */
bool WaveDisplay::turnedOrOver (const juce::MouseEvent& e)
{
    if (! wheelTurn.goesOn (e)) turnsLine = overLine (e.position);
    return turnsLine;
}

void WaveDisplay::mouseMove (const juce::MouseEvent& e)
{
    const bool line = turnedOrOver (e);
    const bool ro = readoutBounds().expanded (4.0f).contains (e.position) || deltaBounds().expanded (3.0f).contains (e.position);
    const bool dl = overDelta (e.position);
    if (line != hoverLine || ro != hoverReadout || dl != hoverDelta) { hoverLine = line; hoverReadout = ro; hoverDelta = dl; repaint(); }
    setMouseCursor (dl ? juce::MouseCursor::PointingHandCursor : (line ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor));
    setTooltip (dl ? juce::String ("Delta: hear only what is being removed, as loud as it was in the input. Click to switch it on / off, or press "
                     "and hold to listen until you let go (drag up or down while holding to move the threshold).")
                   : (line ? juce::String ("Threshold: drag down for more gain reduction (and more loudness unless 1:1 is on). Shift = fine, "
                             "double-click to type a value (4 = -4.00 dB), ") + st::platform::kCmdKey + "-click to reset."
                           : juce::String ("Your input, scrolling: grey up to the threshold, a faint outline above it; purple from the top = gain reduction.")));
}

void WaveDisplay::mouseExit (const juce::MouseEvent&)
{
    hoverLine = hoverReadout = hoverDelta = false;
    repaint();
}

void WaveDisplay::beginThresholdDrag()
{
    dragging = true;
    dragStartDb = threshold();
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
    st::StateUndoManager::takeValuesOf (&proc.undoManager);          // what comes next is another step
    proc.undoManager.setCurrentTransactionName ("Threshold  " + st::params::formatDb (threshold(), 2, true, false));
    repaint();
}

void WaveDisplay::mouseDown (const juce::MouseEvent& e)
{
    if (e.getNumberOfClicks() < 3) st::ValueEntry::closeAny();     // what was typed comes before this
    st::WheelTurn::endAny();
    trail.begin (e);
    if (e.mods.isPopupMenu())
    {
        if (overDelta (e.position)) showDeltaMenu();
        else if (overLine (e.position)) showThresholdMenu();
        return;
    }
    if (overDelta (e.position))
    {
        // press: Delta on now; a long press ends when released, a click toggles
        deltaWasOn = raw (proc, ids::delta) > 0.5f;
        deltaHeld = true;
        deltaDownMs = juce::Time::getMillisecondCounterHiRes();
        proc.undoManager.beginNewTransaction();
        setDelta (true);
        return;
    }
    if (! overLine (e.position)) return;
    if (e.mods.isAltDown() || e.mods.isCommandDown())
    {
        resetThreshold();
        return;
    }
    beginThresholdDrag();
}

void WaveDisplay::mouseDrag (const juce::MouseEvent& e)
{
    const float way = trail.move (e).y;     // the line stays under the pointer
    if (deltaHeld && ! dragging && std::abs (e.position.y - e.mouseDownPosition.y) > 3.0f) beginThresholdDrag();   // also while holding Delta
    if (! juce::exactlyEqual (way, 0.0f)) valueEntry = {};       // left open by the third press of a triple click: the drag counts
    if (dragging) setThreshold (dragStartDb - way * dbRange / getPlot().getHeight());
}

void WaveDisplay::mouseUp (const juce::MouseEvent&)
{
    if (deltaHeld)
    {
        const bool longPress = juce::Time::getMillisecondCounterHiRes() - deltaDownMs > 350.0 || dragging;
        // a click toggles (it was switched on at the press); a long press only lasts while held
        letGoOfDelta (! deltaWasOn && ! longPress);
        repaint();
    }
    endThresholdDrag();
}

void WaveDisplay::setDelta (bool on)
{
    auto& p = proc.param (ids::delta);
    if (on == deltaOn()) return;
    p.beginChangeGesture(); p.setValueNotifyingHost (on ? 1.0f : 0.0f); p.endChangeGesture();
    st::StateUndoManager::writePastOf (&proc.undoManager, p);
}

/** Ends a press on Delta. Only what it has changed for good is a step of the history. */
void WaveDisplay::letGoOfDelta (bool on)
{
    if (! std::exchange (deltaHeld, false)) return;
    setDelta (on);
    if (on == deltaWasOn) return;
    st::StateUndoManager::writePastOf (&proc.undoManager, proc.param (ids::delta), deltaWasOn ? 1.0f : 0.0f);
    proc.undoManager.setCurrentTransactionName (on ? "Delta  On" : "Delta  Off");
}

void WaveDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isAnyModifierKeyDown() && ! e.mods.isPopupMenu() && ! overDelta (e.position) && overLine (e.position)) showEntry();
}

void WaveDisplay::showThresholdMenu()
{
    st::showParameterMenu (*this, proc.param (ids::threshold), [this] { resetThreshold(); },
                           [this] (juce::PopupMenu& m) { m.addItem ("Enter value...", [this] { showEntry(); }); });
}

void WaveDisplay::showDeltaMenu()
{
    st::showParameterMenu (*this, proc.param (ids::delta), [this]
    {
        // as a click that switches it off
        proc.undoManager.beginNewTransaction();
        deltaWasOn = deltaOn();
        deltaHeld = true;
        letGoOfDelta (false);
    });
}

void WaveDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! dragging && turnedOrOver (e)) wheelTurn.turn (proc.param (ids::threshold), &proc.undoManager, e, w);
}

/** A reset or a typed value: one step of the history, if it changes anything. */
void WaveDisplay::setThresholdAsStep (float normalised)
{
    auto& p = proc.param (ids::threshold);
    if (juce::approximatelyEqual (p.convertTo0to1 (p.convertFrom0to1 (normalised)), p.getValue())) return;
    beginThresholdDrag();
    p.setValueNotifyingHost (normalised);
    endThresholdDrag();
}

void WaveDisplay::showEntry()
{
    entry = &valueEntry.open (*this, entryBounds(), st::params::formatDb (threshold(), 2, false, false), [this] (const juce::String& text)
    {
        if (const auto v = st::params::readValue (proc.param (ids::threshold), text)) setThresholdAsStep (*v);
    });
    for (int id : { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId })
        entry->setColour (id, juce::Colours::transparentBlack);   // it types into the readout itself
    entry->setIndents (0, 0);
    entry->applyFontToAllText (st::fonts::semibold (13.55f));
    entry->applyColourToAllText (st::Theme::get().text);
    repaint();
}

} // namespace stmaster
