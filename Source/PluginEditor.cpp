#include "PluginEditor.h"

using namespace stmaster;

StMasterEditor::StMasterEditor (StMasterProcessor& p)
    : EditorBase (p, designWidth, designHeight), proc (p), display (p),
      leftGlass (display, backdropBehind()), rightGlass (display, backdropBehind()),
      meters (p), tray (p), footer (p)
{
    header.setProductName ("Master");
    header.setLogoColour (st::Theme::get().silkMark);
    for (auto* c : header.getChildren())
        if (auto* b = dynamic_cast<st::IconButton*> (c); b != nullptr && b->getTooltip() == "Settings") b->setIcon (st::icons::Icon::gear);
    header.extendSettingsMenu = [this] (juce::PopupMenu& m)
    {
        const bool lock = proc.isGlobalLock();
        m.addItem ("Global Lock (presets keep levels and output settings)", true, lock, [this, lock] { proc.setGlobalLock (! lock); });
        m.addItem ("Show Loudness Readings", true, meters.isLoudnessOpen(), [this] { meters.setLoudnessOpen (! meters.isLoudnessOpen()); });
    };

    auto& content = getContent();
    for (juce::Component* c : { (juce::Component*) &display, (juce::Component*) &leftGlass, (juce::Component*) &rightGlass,
                                (juce::Component*) &meters, (juce::Component*) &tray, (juce::Component*) &footer })
        content.addAndMakeVisible (c);
    for (auto* glass : { &leftGlass, &rightGlass })
    {
        glass->setRadius (ControlTray::glassRadius);
        glass->setBehindPainter ([this] (juce::Graphics& g) { display.paintScene (g); });
        glass->setBackdropStandsStill (true);
    }
    footer.setBufferedToImage (true);
    header.setBufferedToImage (true);
    header.toFront (false);

    meters.dbToY = [this] (float db) { return display.dbToY (db) + (float) display.getY(); };
    meters.onWidthChanged = [this] { placeMeters(); };
    meters.onPenalty = [this] { togglePenalty(); };
    footer.onDither = [this] { toggleDither(); };
    proc.onLoudnessChanged = [this] { meters.loudnessChanged(); if (penalty != nullptr) penalty->refresh(); };

    dim.snap (proc.apvts.getRawParameterValue (ids::bypass)->load() > 0.5f ? 1.0f : 0.0f);
    content.addMouseListener (this, true);   // a click elsewhere closes the popovers
    clock = std::make_unique<st::FrameClock> (display, [this] (double dt) { onFrame (dt); });
    relayout();
}

std::function<void (juce::Graphics&, juce::Rectangle<int>)> StMasterEditor::backdropBehind()
{
    return [this] (juce::Graphics& g, juce::Rectangle<int>)
    {
        g.setOrigin (0, -displayY);   // the panes paint in the display's coordinates
        paintBackground (g, { 0, 0, designWidth, designHeight });
    };
}

StMasterEditor::~StMasterEditor()
{
    getContent().removeMouseListener (this);
    proc.onLoudnessChanged = nullptr;
    clock.reset();
    dither.reset();
    penalty.reset();
}

void StMasterEditor::onFrame (double dt)
{
    display.tick (dt);
    meters.tick (dt);
    tray.tick (dt);
    dim.setTarget (proc.apvts.getRawParameterValue (ids::bypass)->load() > 0.5f ? 1.0f : 0.0f);
    if (dim.tick (dt, 10.0f)) getContent().repaint (0, displayY, designWidth, designHeight - displayY - footerHeight);
    bool move = false;
    if (dither != nullptr) move |= ditherFade.tick (dt, 16.0f);
    if (penalty != nullptr) move |= penaltyFade.tick (dt, 16.0f);
    if (move) placePopovers();
}

void StMasterEditor::placeMeters()
{
    const int h = designHeight - displayY - footerHeight - 2 * panelMargin + 4;
    const int w = (int) (MeterPanel::metersWidth + MeterPanel::loudnessWidth) + 20;
    meters.setBounds (designWidth - panelMargin - 1 - w, displayY + panelMargin - 4, w, h);
    const float boxLeft = (float) meters.getX() + meters.getPanelBox().getX();
    display.setPlotRight (boxLeft - 20.0f);
}

void StMasterEditor::layout (juce::Rectangle<int>)
{
    const auto all = getContent().getLocalBounds();
    display.setBounds (0, displayY, designWidth, designHeight - displayY - footerHeight);
    placeMeters();
    tray.setBounds (0, designHeight - footerHeight - ControlTray::height, ControlTray::width, ControlTray::height);
    leftGlass.setGlassBounds (ControlTray::getGlassBounds (0) + tray.getPosition());
    rightGlass.setGlassBounds (ControlTray::getGlassBounds (1) + tray.getPosition());
    footer.setBounds (all.withTop (designHeight - footerHeight));
    placePopovers();
}

void StMasterEditor::paintBackground (juce::Graphics& g, juce::Rectangle<int> area)
{
    // static: render once per physical scale, blit afterwards
    const float pixelScale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto full = getContent().getLocalBounds();
    if (backdrop.isNull() || std::abs (pixelScale - backdropScale) > 0.01f)
    {
        backdropScale = pixelScale;
        backdrop = juce::Image (juce::Image::RGB, juce::roundToInt ((float) full.getWidth() * pixelScale),
                                juce::roundToInt ((float) full.getHeight() * pixelScale), true);   // (its last row may be half covered)
        {
            juce::Graphics bg (backdrop);
            bg.addTransform (juce::AffineTransform::scale (pixelScale));
            style::paintBackdrop (bg, full.toFloat(), (float) headerHeight - 0.8f, (float) footerHeight);
        }
        // a trace of noise, so the long dark gradient shows no bands
        juce::Random rng (0x5717);
        juce::Image::BitmapData bd (backdrop, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < bd.height; ++y)
            for (int x = 0; x < bd.width; ++x)
            {
                auto* p = bd.getPixelPointer (x, y);
                const float n = rng.nextFloat() + rng.nextFloat() - 0.5f;
                for (int c = 0; c < 3; ++c) p[c] = (juce::uint8) juce::jlimit (0, 255, (int) std::floor ((float) p[c] + n));
            }
    }
    g.setOpacity (1.0f);
    g.drawImage (backdrop, area.toFloat(), juce::RectanglePlacement::stretchToFit);
}

void StMasterEditor::paintOverlay (juce::Graphics& g, juce::Rectangle<int>)
{
    // bypassed: the window dims (the footer stays bright, so Bypass is easy to find again)
    if (dim.current > 0.001f)
    {
        g.setColour (juce::Colours::black.withAlpha (0.42f * dim.current));
        g.fillRect (0, displayY, designWidth, designHeight - displayY - footerHeight);
    }
}

//==============================================================================
void StMasterEditor::closePopover (bool isDither)
{
    if (isDither) dither.reset(); else penalty.reset();
}

void StMasterEditor::toggleDither()
{
    if (dither != nullptr) { closePopover (true); return; }
    dither = std::make_unique<DitherPopover> (proc);
    dither->setBufferedToImage (true);   // it stands still above the moving display
    dither->onClose = [this]
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<StMasterEditor> (this)] { if (safe != nullptr) safe->closePopover (true); });
    };
    getContent().addAndMakeVisible (*dither);
    dither->toFront (true);
    ditherFade.snap (0.0f);
    ditherFade.setTarget (1.0f);
    placePopovers();
}

void StMasterEditor::togglePenalty()
{
    if (penalty != nullptr) { closePopover (false); return; }
    penalty = std::make_unique<PenaltyPopover> (proc);
    penalty->setBufferedToImage (true);
    penalty->onClose = [this]
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<StMasterEditor> (this)] { if (safe != nullptr) safe->closePopover (false); });
    };
    getContent().addAndMakeVisible (*penalty);
    penalty->toFront (true);
    penaltyFade.snap (0.0f);
    penaltyFade.setTarget (1.0f);
    placePopovers();
}

void StMasterEditor::placePopovers()
{
    const int m = st::Popover::margin;
    if (dither != nullptr)
    {
        // just above the footer, centred on the Dither key; fades and slides up
        const auto size = st::Popover::totalSize (DitherPopover::panelWidth, DitherPopover::panelHeight);
        const auto anchor = footer.getDitherAnchor().translated (footer.getX(), footer.getY());
        const int x = juce::jlimit (-m + 8, designWidth - size.x + m - 8, anchor.getCentreX() - size.x / 2);
        const int y = footer.getY() - size.y + m - 4 + juce::roundToInt ((1.0f - ditherFade.current) * 10.0f);
        dither->setBounds (x, y, size.x, size.y);
        dither->setAlpha (ditherFade.current);
    }
    if (penalty != nullptr)
    {
        // left of the meter panel, bottoms aligned with the Loudness Penalty button
        const auto size = st::Popover::totalSize (PenaltyPopover::panelWidth, PenaltyPopover::panelHeight);
        const auto box = meters.getPanelBox().translated ((float) meters.getX(), (float) meters.getY());
        const int x = (int) box.getX() - size.x + m - 10;
        const int y = (int) box.getBottom() - size.y + m + juce::roundToInt ((1.0f - penaltyFade.current) * 10.0f);
        penalty->setBounds (x, y, size.x, size.y);
        penalty->setAlpha (penaltyFade.current);
    }
}

void StMasterEditor::mouseDown (const juce::MouseEvent& e)
{
    // clicks outside an open popover close it (the button that opened it toggles it itself)
    auto inside = [&e] (juce::Component* c) { return c != nullptr && (e.eventComponent == c || c->isParentOf (e.eventComponent)); };
    if (dither != nullptr && ! inside (dither.get()) && ! inside (&footer)) closePopover (true);
    if (penalty != nullptr && ! inside (penalty.get()) && ! inside (&meters)) closePopover (false);
}
