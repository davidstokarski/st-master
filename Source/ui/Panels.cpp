#include "Panels.h"

namespace stmaster
{

namespace
{
    float raw (const StMasterProcessor& p, const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }

    void setParam (StMasterProcessor& p, const juce::String& id, float plain)
    {
        auto& prm = p.param (id);
        prm.beginChangeGesture();
        prm.setValueNotifyingHost (prm.convertTo0to1 (plain));
        prm.endChangeGesture();
    }
}

//==============================================================================
PanelKnob::PanelKnob (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& label, float r)
    : st::Knob (p, um, label), radius (r), caption (label)
{
    setTitle (label);   // screen readers; the caption itself turns into the value
}

void PanelKnob::place (float centreX, float centreY, float captionBaseline, int width)
{
    const int top = (int) std::floor (centreY - radius - 3.0f), x = juce::roundToInt (centreX - (float) width * 0.5f);
    centre = { centreX - (float) x, centreY - (float) top };
    baseline = captionBaseline - (float) top;
    setBounds (x, top, width, juce::roundToInt (baseline + captionFoot));
    repaint();
}

juce::String PanelKnob::valueText() const
{
    const auto text = param.getCurrentValueAsText(), unit = param.getLabel();
    return unit.isEmpty() || text.endsWith (unit) ? text : text + " " + unit;
}

void PanelKnob::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool hot = isShowingValue();
    style::paintKnobFace (g, centre, radius, hot ? 0.045f : 0.0f);
    g.setColour (t.accent);
    style::strokeArc (g, centre, radius - 4.0f, -style::knobTravel, style::knobAngle (getNormalised()), radius > 25.0f ? 2.4f : 2.24f);
    paintFace (g);

    g.setColour (hot ? t.text : t.silkInk);
    style::textOn (g, hot ? valueText() : caption, st::fonts::semibold (12.4f), centre.x, baseline);
}

//==============================================================================
BalanceKnob::BalanceKnob (StMasterProcessor& p) : PanelKnob (p.param (ids::balance), &p.undoManager, "Balance", 27.2f)
{
    shape.snap (getNormalised());
}

void BalanceKnob::tick (double dt)
{
    shape.setTarget (getNormalised());
    if (juce::exactlyEqual (shape.current, shape.target)) return;
    shape.tick (dt, 26.0f);
    repaint (juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (centre).reduced (6.0f).getSmallestIntegerContainer());
}

void BalanceKnob::paint (juce::Graphics& g)
{
    PanelKnob::paint (g);
    g.setColour (st::Theme::get().textFaint);
    const auto font = st::fonts::medium (10.45f);
    style::textOn (g, "Limit", font, centre.x - 23.2f, centre.y + 34.4f);
    style::textOn (g, "Clip", font, centre.x + 23.2f, centre.y + 34.4f);
}

void BalanceKnob::paintFace (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float r = radius * 0.92f, w = r * 0.5f, x = centre.x, y = centre.y + 0.8f;
    const float foot = y + r * 0.42f, ceiling = y - r * 0.2f, top = y - r * 0.56f;
    const float roundness = w * juce::jmap (shape.current, 0.98f, 0.16f);

    juce::Path in;
    in.startNewSubPath (x - w * 1.25f, foot);
    in.cubicTo (x - w * 0.6f, foot, x - w * 0.62f, top, x, top);
    in.cubicTo (x + w * 0.62f, top, x + w * 0.6f, foot, x + w * 1.25f, foot);
    const float dashes[] = { 1.2f, 2.0f };
    juce::Path dashed;
    juce::PathStrokeType (0.96f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createDashedStroke (dashed, in, dashes, 2, {}, 4.0f);
    g.setColour (style::grColour().withAlpha (0.85f));
    g.fillPath (dashed);

    const float flat = w * 0.62f - roundness * 0.6f;   // half the width of the cut top
    juce::Path out;
    out.startNewSubPath (x - w * 1.25f, foot);
    out.cubicTo (x - w * 0.8f, foot, x - w * 0.86f, ceiling, x - flat, ceiling);
    out.lineTo (x + flat, ceiling);
    out.cubicTo (x + w * 0.86f, ceiling, x + w * 0.8f, foot, x + w * 1.25f, foot);
    g.setColour (t.accent.withAlpha (0.16f));
    g.fillPath (out);
    g.setColour (t.accent);
    g.strokePath (out, juce::PathStrokeType (1.52f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

//==============================================================================
ThresholdDial::ThresholdDial (StMasterProcessor& p)
    : st::Knob (p.param (ids::threshold), &p.undoManager, "Threshold"), live (p.getEngine().history)
{
    setTitle ("Threshold");
}

bool ThresholdDial::hitTest (int x, int y)
{
    return middle().getDistanceFrom ({ (float) x, (float) y }) <= outerRadius;
}

void ThresholdDial::childBoundsChanged (juce::Component* child)
{
    // the text field for typing a value opens over the number (st::Knob puts it at the bottom edge)
    const auto place = juce::Rectangle<int> (84, 26).withCentre ({ width / 2, juce::roundToInt (centreY - 4.0f) });
    if (child != nullptr && child->getBounds() != place) child->setBounds (place);
}

void ThresholdDial::addTick (juce::Path& p, int i)
{
    style::addRadial (p, middle(), style::knobAngle ((float) i / (float) (numTicks - 1)), 59.2f, i % 12 == 0 ? 69.6f : 65.6f);
}

juce::Rectangle<int> ThresholdDial::tickArea (int first, int last)
{
    juce::Path p;
    for (int i = juce::jmax (0, first); i <= juce::jmin (numTicks - 1, last); ++i) addTick (p, i);
    return p.getBounds().expanded (2.0f).getSmallestIntegerContainer();
}

void ThresholdDial::tick (double dt)
{
    live.update (dt, 0.12f);
    const float db = std::abs (live.grDb);

    // tick i lights at i / 72 of the scale; none at rest
    const float scaled = juce::jlimit (0.0f, 1.0f, db / fullScaleDb) * (float) (numTicks - 1);
    const float now = db < 0.02f ? 0.0f : juce::jmin ((float) numTicks, scaled + juce::jmin (1.0f, scaled));
    if (std::abs (now - lit) > 0.04f || (now <= 0.0f && lit > 0.0f))
    {
        repaint (tickArea ((int) std::floor (juce::jmin (lit, now)), (int) std::ceil (juce::jmax (lit, now))));
        lit = now;
    }

    // the number changes 12 times a second at most, so it can be read
    sinceText += dt;
    if (sinceText < 1.0 / 12.0) return;
    const auto text = "GR " + juce::String (db, 1);
    if (text == liveText) return;
    sinceText = 0.0;
    liveText = text;
    repaint (juce::Rectangle<int> (80, 20).withCentre ({ width / 2, juce::roundToInt (centreY + 53.0f) }));
}

void ThresholdDial::renderBase (float scale)
{
    baseScale = scale;
    base = juce::Image (juce::Image::ARGB, juce::roundToInt ((float) width * scale), juce::roundToInt ((float) height * scale), true);
    juce::Graphics g (base);
    g.addTransform (juce::AffineTransform::scale (scale));

    const auto c = middle();
    const auto disc = juce::Rectangle<float> (2.0f * outerRadius, 2.0f * outerRadius).withCentre (c);
    juce::Path outline;
    outline.addEllipse (disc);
    juce::DropShadow (juce::Colours::black.withAlpha (0.6f), 22, { 0, 8 }).drawForPath (g, outline);
    g.setColour (style::dialWell());
    g.fillEllipse (disc);
    g.setColour (juce::Colours::white.withAlpha (0.14f));
    g.drawEllipse (disc, 0.8f);

    juce::Path ticks;
    for (int i = 0; i < numTicks; ++i) addTick (ticks, i);
    g.setColour (style::dialTick());
    g.strokePath (ticks, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    style::paintKnobFace (g, c, 54.4f);
}

void ThresholdDial::paint (juce::Graphics& g)
{
    stillDial.draw (g, *this, getLocalBounds(), { getNormalised(), (isShowingValue() ? 1 : 0) + (getNumChildComponents() == 0 ? 2 : 0) },
                    [this] (juce::Graphics& to) { paintStill (to); });
    stillLive.draw (g, *this, getLocalBounds(), { lit, liveText }, [this] (juce::Graphics& to) { paintLive (to); });
}

/** The dial with its value. */
void ThresholdDial::paintStill (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (base.isNull() || std::abs (scale - baseScale) > 0.01f) renderBase (scale);
    g.setOpacity (1.0f);
    g.drawImage (base, getLocalBounds().toFloat());

    const auto c = middle();
    if (isShowingValue())
    {
        g.setColour (juce::Colours::white.withAlpha (0.03f));
        g.fillEllipse (juce::Rectangle<float> (107.0f, 107.0f).withCentre (c));
    }
    const float angle = style::knobAngle (getNormalised());
    g.setColour (t.accent);
    style::strokeArc (g, c, 47.2f, -style::knobTravel, angle, 3.52f);
    juce::Path mark;
    style::addRadial (mark, c, angle, 43.2f, 51.2f);
    g.setColour (t.silkMark);
    g.strokePath (mark, juce::PathStrokeType (2.08f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (getNumChildComponents() == 0)   // not while a value is being typed
    {
        const float tenths = std::round (getParameter().convertFrom0to1 (getNormalised()) * 10.0f) * 0.1f;
        g.setColour (t.text);
        style::textOn (g, juce::String (std::abs (tenths) < 0.05f ? 0.0f : tenths, 1), st::fonts::semibold (29.0f), c.x, c.y + 5.6f);
    }
    g.setColour (t.textDim);
    style::textOn (g, "Threshold", st::fonts::medium (12.1f), c.x, c.y + 22.4f);
}

/** The ticks lit by the gain reduction, and its number. */
void ThresholdDial::paintLive (juce::Graphics& g) const
{
    if (const int whole = (int) lit; lit > 0.0f)
    {
        const juce::PathStrokeType tickStroke (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        juce::Path on, next;
        for (int i = 0; i < whole; ++i) addTick (on, i);
        g.setColour (style::grColour());
        g.strokePath (on, tickStroke);
        if (whole < numTicks)
        {
            addTick (next, whole);
            g.setColour (style::grColour().withAlpha (lit - (float) whole));
            g.strokePath (next, tickStroke);
        }
    }
    const auto c = middle();
    g.setColour (style::grColour());
    style::textOn (g, liveText, st::fonts::semibold (11.6f), c.x, c.y + 56.8f);
}

//==============================================================================
ChainButton::ChainButton (StMasterProcessor& p) : juce::Button ("Link"), proc (p)
{
    setTooltip ("Chain: Transients and Sustain move together. Switch it off to set them separately "
                "(e.g. low Transients for punch, higher Sustain to keep the centre steady).");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void ChainButton::clicked()
{
    const bool on = raw (proc, ids::linkLock) > 0.5f;
    proc.undoManager.beginNewTransaction();
    setParam (proc, ids::linkLock, on ? 0.0f : 1.0f);
    proc.undoManager.setCurrentTransactionName (on ? "Link Chain  Off" : "Link Chain  On");
    repaint();
}

void ChainButton::paintButton (juce::Graphics& g, bool highlighted, bool)
{
    const auto& t = st::Theme::get();
    const bool on = raw (proc, ids::linkLock) > 0.5f;
    const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (26.0f, 20.0f);
    if (highlighted)
    {
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRoundedRectangle (r, 6.4f);
    }
    juce::Path links;
    for (float x : { -8.8f, -1.6f })
        links.addRoundedRectangle (r.getCentreX() + x, r.getCentreY() - 3.6f, 10.4f, 7.2f, 3.6f);
    g.setColour (on ? t.accent.interpolatedWith (juce::Colours::white, 0.2f) : t.textFaint.withAlpha (highlighted ? 1.0f : 0.7f));
    g.strokePath (links, juce::PathStrokeType (1.44f));
}

//==============================================================================
ControlTray::ControlTray (StMasterProcessor& p) : proc (p), chain (p)
{
    setInterceptsMouseClicks (false, true);   // between and above the panels the display gets the mouse
    addAndMakeVisible (left);
    addAndMakeVisible (right);
    auto make = [this] (const juce::String& id, const char* label, float radius)
    {
        return std::make_unique<PanelKnob> (proc.param (id), &proc.undoManager, label, radius);
    };
    auto bal = std::make_unique<BalanceKnob> (proc);
    balance = bal.get();
    add (left, std::move (bal),
         "Balance: the mix of limiting and clipping. 0% = pure limiting (smooth, gentle on the top end), 50% = punch with clean exposed "
         "passages, 100% = pure clipping (most punch and loudness).");
    add (left, make (ids::smooth, "Smooth", 20.8f),
         "Softens the clipping: a short look ahead turns each clipped peak into a quick dip. Raise it to take distortion and treble bite out, "
         "at the cost of a little loudness. The latency stays the same.");
    add (left, make (ids::release, "Release", 20.8f),
         "How quickly the limiting recovers: faster = tighter, louder, more forward; slower = smoother on dense low end. "
         "No effect at Balance 100%.");
    add (right, make (ids::transientLink, "Transients", 22.4f),
         "Stereo link on fast peaks: 0% = left and right react separately (widest), higher keeps the centre steady when a sharp peak hits one side");
    add (right, make (ids::sustainLink, "Sustain", 22.4f),
         "Stereo link on sustained sounds: higher stops the image pulling left or right during heavy limiting");
    auto thr = std::make_unique<ThresholdDial> (proc);
    dial = thr.get();
    add (*this, std::move (thr),
         "Threshold: peaks above it are held back and the rest comes up (also draggable in the display). The ring shows the live gain reduction.");
    right.addAndMakeVisible (chain);

    lastT = raw (proc, ids::transientLink);
    lastS = raw (proc, ids::sustainLink);
    lastLock = raw (proc, ids::linkLock) > 0.5f;
    proc.apvts.addParameterListener (ids::transientLink, this);
    proc.apvts.addParameterListener (ids::sustainLink, this);
    proc.apvts.addParameterListener (ids::linkLock, this);
    startTimerHz (10);
}

ControlTray::~ControlTray()
{
    stopTimer();
    proc.apvts.removeParameterListener (ids::transientLink, this);
    proc.apvts.removeParameterListener (ids::sustainLink, this);
    proc.apvts.removeParameterListener (ids::linkLock, this);
    cancelPendingUpdate();
}

void ControlTray::add (juce::Component& parent, std::unique_ptr<st::Knob> k, const char* tip)
{
    k->setTooltip (tip);
    parent.addAndMakeVisible (*k);
    knobs.push_back (std::move (k));
}

st::Knob* ControlTray::getKnob (const juce::String& id) const
{
    for (auto& k : knobs)
        if (k->getParameter().getParameterID() == id) return k.get();
    return nullptr;
}

void ControlTray::handleAsyncUpdate()
{
    // the chain: whichever of Transients / Sustain moved, the other follows
    if (syncing) return;
    const float t = raw (proc, ids::transientLink), s = raw (proc, ids::sustainLink);
    const bool lock = raw (proc, ids::linkLock) > 0.5f;
    if (lock && std::abs (t - s) > 0.01f)
    {
        syncing = true;
        const bool tMoved = std::abs (t - lastT) > 0.01f || ! lastLock;
        if (tMoved) { auto& prm = proc.param (ids::sustainLink); prm.setValueNotifyingHost (prm.convertTo0to1 (t)); }
        else        { auto& prm = proc.param (ids::transientLink); prm.setValueNotifyingHost (prm.convertTo0to1 (s)); }
        syncing = false;
    }
    lastT = raw (proc, ids::transientLink);
    lastS = raw (proc, ids::sustainLink);
    lastLock = lock;
    chain.repaint();
}

void ControlTray::timerCallback()
{
    // Release and the links do nothing at Balance 100 %: dim them, like a hint
    const bool pureClip = raw (proc, ids::balance) >= 99.95f;
    for (auto* id : { &ids::release, &ids::transientLink, &ids::sustainLink })
        if (auto* k = getKnob (*id)) k->setAlpha (pureClip ? 0.45f : 1.0f);
}

void ControlTray::resized()
{
    dial->setBounds (226, 0, ThresholdDial::width, ThresholdDial::height);
    left.setBounds (getGlassBounds (0));
    right.setBounds (getGlassBounds (1));

    // on the glass; the window's coordinates minus the corner of each sheet (16, 530 and 333, 530)
    auto at = [this] (const juce::String& id, float x, float y, int w) { static_cast<PanelKnob*> (getKnob (id))->place (x, y, 93.2f, w); };
    at (ids::balance, 56.0f, 41.2f, 88);
    at (ids::smooth, 134.4f, 47.6f, 62);
    at (ids::release, 196.8f, 47.6f, 62);
    at (ids::transientLink, 134.2f, 47.6f, 70);
    at (ids::sustainLink, 230.2f, 47.6f, 70);
    chain.setBounds (juce::Rectangle<int> (26, 26).withCentre ({ 182, 48 }));
}

//==============================================================================
LookaheadBox::LookaheadBox (juce::RangedAudioParameter& p, juce::UndoManager* um) : st::NumberBox (p, um, "Lookahead")
{
    setFlatStyle (true);
    extendContextMenu = [this] (juce::PopupMenu& menu)
    {
        menu.addSeparator();
        for (const float ms : limits::lookaheadSteps)
        {
            const float n = param.convertTo0to1 (ms);
            menu.addItem (param.getText (n, 32), true, std::abs (n - param.getValue()) < 1.0e-4f, [safe = juce::Component::SafePointer<LookaheadBox> (this), n]
            {
                if (safe != nullptr) safe->setNormalisedAsGesture (n);
            });
        }
        menu.addSeparator();
    };
}

FooterBar::FooterBar (StMasterProcessor& p)
    : proc (p),
      oversampling (p.param (ids::oversampling), &p.undoManager),
      lookahead (p.param (ids::lookahead), &p.undoManager),
      truePeak (p.param (ids::truePeak), &p.undoManager, "True Peak"),
      dc (p.param (ids::dcFilter), &p.undoManager, "DC"),
      unity (p.param (ids::unityGain), &p.undoManager, "1:1"),
      external (p.param (ids::external), &p.undoManager, "EXT"),
      bypass (p.param (ids::bypass), &p.undoManager, "Bypass"),
      input (p.param (ids::inputGain), &p.undoManager, "In"),
      output (p.param (ids::output), &p.undoManager, "Out")
{
    oversampling.setFlatStyle (true);
    oversampling.setCaption ("Oversampling");
    oversampling.setTakesWheel (false);         // both change the latency
    oversampling.setTooltip ("Oversampling: less harsh, grainy edge from heavy clipping, at the cost of CPU and latency. Choose by ear.");
    lookahead.setTooltip ("Lookahead of the limiter: longer = cleaner bass under heavy limiting, with a little less loudness and more latency. "
                          "3 ms keeps notes clean down to about 80 Hz, 5 ms to 50 Hz, 10 ms to 25 Hz. It works best at Balance 50% and below; "
                          "at 100% there is only clipping and it does nothing. Drag, or double-click to type.");
    truePeak.setTooltip ("True Peak: also hold inter-sample peaks (dBTP) at the ceiling, for streaming and lossy formats");
    dc.setTooltip ("DC: remove DC offset so both halves of the waveform reach the threshold evenly");
    unity.setTooltip ("1:1: no make-up gain. Lowering the threshold only trims the peaks (they land at threshold + Out), "
                      "so you judge the sound without the level boost.");
    bypass.setTooltip ("Bypass: click-free, latency compensated. The loudness readings hold while it's on.");
    input.setFlatStyle (true);
    input.setTooltip ("Input gain into ST Master (-24 to +24 dB). The IN meter shows the level after it. Drag, or double-click to type.");
    output.setFlatStyle (true);
    output.setTooltip ("Out: the ceiling. With 1:1 off, peaks never go above it (-1.00 for streaming, -0.10 to -0.30 for CD or club); "
                       "with 1:1 on they land at threshold + Out. Drag, or double-click to type.");
    dither.setDropdownArrow (true);
    dither.onClick = [this] { if (onDither) onDither(); };
    lock.onClick = [this]
    {
        proc.setGlobalLock (! proc.isGlobalLock());
        refresh();
    };

    for (juce::Component* c : { (juce::Component*) &oversampling, (juce::Component*) &lookahead, (juce::Component*) &truePeak, (juce::Component*) &dither,
                                (juce::Component*) &dc, (juce::Component*) &unity, (juce::Component*) &external, (juce::Component*) &lock,
                                (juce::Component*) &input, (juce::Component*) &output, (juce::Component*) &bypass })
        addAndMakeVisible (c);
    refresh();
    startTimerHz (6);
}

void FooterBar::refresh()
{
    lookahead.setAlpha (raw (proc, ids::balance) >= 99.95f ? 0.45f : 1.0f);   // does nothing then, like Release
    const int bits = ditherBits (juce::roundToInt (raw (proc, ids::dither)));
    const int shape = juce::roundToInt (raw (proc, ids::noiseShaping));
    static const char* letters[] = { "", "B", "O", "W" };
    const juce::String text = bits == 0 ? juce::String ("Off") : juce::String (bits) + (shape > 0 ? juce::String (" (") + letters[shape] + ")" : juce::String());
    if (text != lastDither)
    {
        lastDither = text;
        dither.setButtonText (text);
        dither.setDimmedText ("Dither  ");
    }
    const bool lk = proc.isGlobalLock();
    if (lk != lastLock || lock.getButtonText().isEmpty())
    {
        lastLock = lk;
        lock.setButtonText (lk ? "On" : "Off");
        lock.setDimmedText ("Global Lock  ");
        lock.setTooltip (lk ? "Global Lock is on: loading a preset changes only the sound controls (Balance, Smooth, Release, links) and keeps "
                              "the threshold, In, Out, 1:1, oversampling, lookahead, True Peak, DC and dither. Click to switch it off."
                            : "Global Lock is off: presets load everything but EXT, Delta and Bypass. Click to keep your levels and output settings when loading presets.");
    }
    const bool sc = proc.isSidechainConnected();
    if (sc != lastSc || external.getTooltip().isEmpty())
    {
        lastSc = sc;
        external.setTooltip (sc ? "EXT: the side-chain input controls the gain reduction instead of the main audio (ducking, "
                                  "a low-cut key so sub-bass doesn't trigger it). The output isn't held under the ceiling then."
                                : "EXT: react to the side-chain input. Route a side chain to ST Master in your DAW first; until then it "
                                  "uses the main input.");
    }
}

void FooterBar::timerCallback() { refresh(); }

void FooterKey::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float x = (float) getWidth() * 0.5f;
    const auto lit = t.accent.interpolatedWith (juce::Colours::white, 0.3f);
    if (isOn())
    {
        g.setColour (lit);
        g.fillRoundedRectangle (x - 7.2f, 0.8f, 14.4f, 1.92f, 0.96f);
    }
    g.setColour (isOn() ? lit : isMouseOver() ? t.text : t.silkInkQuiet);
    style::textOn (g, text, st::fonts::semibold (14.0f), x, 24.8f);
}

void FooterBar::paint (juce::Graphics& g)
{
    for (float x : { 150.4f, 296.8f, 379.2f, 493.6f, 628.0f, 741.6f, 906.4f })
        st::paint::fadedLine (g, { x, 10.8f }, { x, 30.0f }, juce::Colours::white.withAlpha (0.09f), 0.8f, 0.2f);
}

void FooterBar::resized()
{
    const int h = getHeight();
    auto at = [h] (juce::Component& c, int centreX, int w) { c.setBounds (centreX - w / 2, 0, w, h); };
    at (oversampling, 80, 140);
    at (lookahead, 224, 142);
    at (truePeak, 338, 78);
    at (dither, 437, 108);
    at (dc, 518, 36);
    at (unity, 557, 38);
    at (external, 601, 46);
    at (lock, 685, 108);
    at (input, 786, 82);
    at (output, 865, 76);
    at (bypass, 962, 92);
}

//==============================================================================
DitherPopover::DitherPopover (StMasterProcessor& p)
    : st::Popover ("Dither", "set it to your export's bit depth"),
      bits (p.param (ids::dither), &p.undoManager, { "Off", "16", "18", "20", "22", "24" }),
      shaping (p.param (ids::noiseShaping), &p.undoManager)
{
    bits.setTooltip ("Bit depth of the file you export: picking one turns dither on (it's always the very last step)");
    shaping.setTooltip ("Noise shaping moves the dither hiss up into the highest treble, where it's much harder to hear");
    addAndMakeVisible (bits);
    addAndMakeVisible (shaping);
}

void DitherPopover::layoutContent (juce::Rectangle<int> c)
{
    bitsRow = c.removeFromTop (28);
    c.removeFromTop (10);
    shapingRow = c.removeFromTop (28);
    c.removeFromTop (8);
    noteRow = c;
    bits.setBounds (bitsRow.withTrimmedLeft (110));
    shaping.setBounds (shapingRow.withTrimmedLeft (110));
}

void DitherPopover::paintContent (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    st::paint::caption (g, "Bit depth", bitsRow.toFloat().withWidth (104.0f), t.textDim, juce::Justification::centredLeft, 10.5f);
    st::paint::caption (g, "Shaping", shapingRow.toFloat().withWidth (104.0f), t.textDim, juce::Justification::centredLeft, 10.5f);
    g.setFont (st::fonts::regular (11.5f));
    g.setColour (t.textFaint);
    g.drawFittedText ("24-bit or anything processed further: 24, None. 16-bit masters (CD, DDP): 16, Optimized (Weighted for quiet "
                      "acoustic material). Turn your DAW's own dither off.", noteRow, juce::Justification::topLeft, 3, 1.0f);
}

//==============================================================================
PenaltyPopover::PenaltyPopover (StMasterProcessor& p) : st::Popover ("Loudness Penalty", "playback on streaming services"), proc (p)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    refresh();
}

PenaltyPopover::~PenaltyPopover()
{
    proc.setPreviewService (-1);   // closing always ends the preview
}

void PenaltyPopover::layoutContent (juce::Rectangle<int> c)
{
    status = c.removeFromBottom (34);
    list = c;
}

int PenaltyPopover::rowAt (juce::Point<int> pos) const
{
    if (! list.contains (pos)) return -1;
    const int i = (pos.y - list.getY()) / rowHeight;
    return i < 7 ? i : -1;
}

void PenaltyPopover::mouseMove (const juce::MouseEvent& e)
{
    const int h = rowAt (e.getPosition());
    if (h != hover) { hover = h; repaint(); }
}

void PenaltyPopover::mouseExit (const juce::MouseEvent&) { hover = -1; repaint(); }

void PenaltyPopover::mouseDown (const juce::MouseEvent& e)
{
    const int i = rowAt (e.getPosition());
    if (i < 0) return;
    proc.setPreviewService (proc.getPreviewService() == i ? -1 : i);
    refresh();
}

void PenaltyPopover::refresh()
{
    // Only what changed: the popover is kept as a picture, and with its shadow it is a large one to draw again.
    const auto& l = proc.getEngine().loudness;
    const bool ready = l.getSeconds() >= 10.0 && l.getIntegrated() > dsp::LoudnessMeter::silence;
    const auto& services = dsp::getStreamingServices();
    const int preview = proc.getPreviewService();
    if (preview != previewing) { previewing = preview; repaint(); }

    std::array<Value, 7> now;
    for (size_t i = 0; i < now.size(); ++i)
    {
        now[i].text = "-";
        if (! ready) continue;
        const float pen = dsp::penaltyFor (services[i], l.getIntegrated(), l.getTruePeakDb());
        now[i] = { (pen > 0.05f ? "+" : "") + juce::String (pen, 1) + " dB", pen < -0.05f ? -1 : (pen > 0.05f ? 1 : 0) };
    }
    if (now != values)
    {
        values = std::move (now);
        repaint (list.withTrimmedLeft (list.getWidth() - valueWidth));
    }

    juce::String msg;
    if (! ready) msg = "Play at least 10 seconds of your track (the values come from LUFS-I and the true peak).";
    else if (preview >= 0)
    {
        const float gain = proc.getPreviewGainDb();
        msg = "Previewing " + juce::String (services[(size_t) preview].name) + ": playback turned "
            + (gain < 0.0f ? "down " : "up ") + juce::String (std::abs (gain), 1) + " dB. Click again or close to stop.";
    }
    else msg = "Click a service to hear your track at its playback level. Penalties are a check, not a target.";
    if (msg != message) { message = msg; repaint (status); }
}

void PenaltyPopover::paintContent (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto& services = dsp::getStreamingServices();
    for (int i = 0; i < 7; ++i)
    {
        auto r = juce::Rectangle<int> (list.getX(), list.getY() + i * rowHeight, list.getWidth(), rowHeight).toFloat();
        const bool active = previewing == i;
        if (active || hover == i)
        {
            const auto tab = r.reduced (0.0f, 2.0f);
            if (active) st::paint::liftedTab (g, tab, 7.0f, hover == i, t.accent);
            else
            {
                g.setColour (juce::Colours::white.withAlpha (0.05f));
                g.fillRoundedRectangle (tab, 7.0f);
            }
        }
        auto row = r.reduced (12.0f, 0.0f);
        g.setFont (st::fonts::medium (13.0f));
        g.setColour (active ? t.text : t.textDim);
        g.drawText (services[(size_t) i].name, row, juce::Justification::centredLeft, false);
        g.setFont (st::fonts::regular (11.5f));
        g.setColour (t.textFaint);
        g.drawText (juce::String ((int) services[(size_t) i].referenceLufs) + " LUFS", row.withTrimmedLeft (130.0f).withWidth (80.0f),
                    juce::Justification::centredLeft, false);

        const auto& value = values[(size_t) i];
        g.setFont (st::fonts::semibold (13.5f));
        g.setColour (value.direction < 0 ? t.danger : (value.direction > 0 ? t.positive : t.textDim));
        g.drawText (value.text, row, juce::Justification::centredRight, false);
    }

    g.setFont (st::fonts::regular (11.5f));
    g.setColour (t.textDim);
    g.drawFittedText (message, status.reduced (4, 0), juce::Justification::centredLeft, 2, 1.0f);
}

} // namespace stmaster
