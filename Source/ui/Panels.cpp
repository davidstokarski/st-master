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

    const juce::String downArrow (juce::CharPointer_UTF8 (" \xe2\x96\xbe"));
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
    auto r = getLocalBounds().toFloat().withSizeKeepingCentre (24.0f, 24.0f);
    if (highlighted)
    {
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillEllipse (r);
    }
    st::icons::draw (g, st::icons::Icon::link, r.reduced (3.0f), on ? t.accent2 : t.textFaint.withAlpha (highlighted ? 1.0f : 0.8f), 1.7f);
}

//==============================================================================
ControlTray::ControlTray (StMasterProcessor& p) : proc (p), chain (p)
{
    using S = st::Knob::Size;
    using L = st::Knob::Look;
    knob (ids::balance, "Balance", S::large, L::ringed,
          "Balance: the mix of limiting and clipping. 0% = pure limiting (smooth, gentle on the top end), 50% = punch with clean exposed "
          "passages, 100% = pure clipping (most punch and loudness).");
    knob (ids::smooth, "Smooth", S::medium, L::classic,
          "Softens the clipping: raise it to take distortion and treble bite out, at the cost of a little loudness");
    knob (ids::release, "Release", S::medium, L::classic,
          "How quickly the limiting recovers: faster = tighter, louder, more forward; slower = smoother on dense low end. "
          "No effect at Balance 100%.");
    knob (ids::transientLink, "Transients", S::medium, L::classic,
          "Stereo link on fast peaks: 0% = left and right react separately (widest), higher keeps the centre steady when a sharp peak hits one side");
    knob (ids::sustainLink, "Sustain", S::medium, L::classic,
          "Stereo link on sustained sounds: higher stops the image pulling left or right during heavy limiting");
    addAndMakeVisible (chain);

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

st::Knob& ControlTray::knob (const juce::String& id, const char* label, st::Knob::Size size, st::Knob::Look look, const char* tip)
{
    auto k = std::make_unique<st::Knob> (proc.param (id), &proc.undoManager, label);
    k->setSize (size);
    k->setLook (look);
    k->setColour (st::Theme::get().accent);
    k->setTooltip (tip);
    addAndMakeVisible (*k);
    knobs.push_back (std::move (k));
    return *knobs.back();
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
    box = juce::Rectangle<float> (6.0f, 30.0f, (float) getWidth() - 12.0f, 74.0f);
    dividers.clear();
    const int ky = 42, kw = 76, kh = 80;
    int x = 18;
    getKnob (ids::balance)->setBounds (x, 8, 116, 136);  x += 124;
    dividers.push_back ((float) x - 4.0f);
    getKnob (ids::smooth)->setBounds (x, ky, kw, kh);    x += kw;
    getKnob (ids::release)->setBounds (x, ky, kw, kh);   x += kw + 12;
    dividers.push_back ((float) x - 6.0f);
    getKnob (ids::transientLink)->setBounds (x, ky, kw + 6, kh); x += kw + 6;
    chain.setBounds (x, ky + 18, 30, 30);                 x += 30;
    getKnob (ids::sustainLink)->setBounds (x, ky, kw, kh);
}

void ControlTray::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    style::paintGlass (g, box, 16.0f);
    for (float x : dividers)
        st::paint::fadedLine (g, { x, box.getY() + 10.0f }, { x, box.getBottom() + 30.0f }, juce::Colours::white.withAlpha (0.08f), 1.0f, 0.35f);
    // caption over the link pair
    const auto* tk = getKnob (ids::transientLink);
    const auto* sk = getKnob (ids::sustainLink);
    if (tk != nullptr && sk != nullptr)
        st::paint::caption (g, "Channel Link", juce::Rectangle<float> ((float) tk->getX(), box.getY() - 20.0f, (float) (sk->getRight() - tk->getX()), 14.0f),
                            t.textDim.withAlpha (0.9f), juce::Justification::centred, 10.5f);
}

//==============================================================================
FooterBar::FooterBar (StMasterProcessor& p)
    : proc (p),
      oversampling (p.param (ids::oversampling), &p.undoManager),
      truePeak (p.param (ids::truePeak), &p.undoManager, "True Peak", st::Theme::get().accent2),
      dc (p.param (ids::dcFilter), &p.undoManager, "DC", st::Theme::get().accent2),
      unity (p.param (ids::unityGain), &p.undoManager, "1:1", st::Theme::get().accent2),
      external (p.param (ids::external), &p.undoManager, "EXT", st::Theme::get().accent2),
      bypass (p.param (ids::bypass), &p.undoManager, "Bypass", st::Theme::get().danger),
      input (p.param (ids::inputGain), &p.undoManager, "In"),
      output (p.param (ids::output), &p.undoManager, "Out")
{
    oversampling.setFlatStyle (true);
    oversampling.setCaption ("Oversampling");
    oversampling.setTooltip ("Oversampling: less harsh, grainy edge from heavy clipping, at the cost of CPU and latency. Choose by ear.");
    truePeak.setFlatStyle (true);
    truePeak.setTooltip ("True Peak: also hold inter-sample peaks (dBTP) at the ceiling, for streaming and lossy formats");
    dc.setFlatStyle (true);
    dc.setTooltip ("DC: remove DC offset so both halves of the waveform reach the threshold evenly");
    unity.setFlatStyle (true);
    unity.setTooltip ("1:1: no make-up gain. Lowering the threshold only trims the peaks (they land at threshold + Out), "
                      "so you judge the sound without the level boost.");
    external.setFlatStyle (true);
    bypass.setFlatStyle (true);
    bypass.setTooltip ("Bypass: click-free, latency compensated. The loudness readings hold while it's on.");
    input.setFlatStyle (true);
    input.setTooltip ("Input gain into ST Master (-24 to +24 dB). The IN meter shows the level after it.");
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

    for (juce::Component* c : { (juce::Component*) &oversampling, (juce::Component*) &truePeak, (juce::Component*) &dither,
                                (juce::Component*) &dc, (juce::Component*) &unity, (juce::Component*) &external, (juce::Component*) &lock,
                                (juce::Component*) &input, (juce::Component*) &output, (juce::Component*) &bypass })
        addAndMakeVisible (c);
    refresh();
    startTimerHz (6);
}

void FooterBar::refresh()
{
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
                              "the threshold, In, Out, 1:1, oversampling, True Peak, DC and dither. Click to switch it off."
                            : "Global Lock is off: presets load everything. Click to keep your levels and output settings when loading presets.");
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

void FooterBar::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    style::paintTray (g, r);
    for (float x : dividers)
        st::paint::fadedLine (g, { x + 0.5f, r.getY() + 9.0f }, { x + 0.5f, r.getBottom() - 9.0f }, juce::Colours::white.withAlpha (0.10f), 1.0f, 0.5f);
}

void FooterBar::resized()
{
    auto r = getLocalBounds().reduced (24, 0);
    dividers.clear();
    auto divide = [this, &r] { dividers.push_back ((float) r.getX() + 8.0f); r.removeFromLeft (16); };
    oversampling.setBounds (r.removeFromLeft (148));
    divide();
    truePeak.setBounds (r.removeFromLeft (92));
    divide();
    dither.setBounds (r.removeFromLeft (112));
    divide();
    dc.setBounds (r.removeFromLeft (50));
    unity.setBounds (r.removeFromLeft (52));
    external.setBounds (r.removeFromLeft (58));

    bypass.setBounds (r.removeFromRight (78));
    r.removeFromRight (4);
    dividers.push_back ((float) r.getRight() - 4.0f);
    r.removeFromRight (12);
    output.setBounds (r.removeFromRight (104));
    input.setBounds (r.removeFromRight (98));
    r.removeFromRight (4);
    dividers.push_back ((float) r.getRight() - 4.0f);
    r.removeFromRight (12);
    lock.setBounds (r.removeFromRight (128));
}

//==============================================================================
DitherPopover::DitherPopover (StMasterProcessor& p)
    : st::Popover ("Dither", "set it to your export's bit depth"), proc (p),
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
                      "acoustic material). Turn your DAW's own dither off.", noteRow, juce::Justification::topLeft, 3);
}

//==============================================================================
PenaltyPopover::PenaltyPopover (StMasterProcessor& p) : st::Popover ("Loudness Penalty", "playback on streaming services"), proc (p)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    startTimerHz (4);
}

PenaltyPopover::~PenaltyPopover()
{
    stopTimer();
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
    repaint();
}

void PenaltyPopover::paintContent (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto& l = proc.getEngine().loudness;
    const bool ready = l.getSeconds() >= 10.0 && l.getIntegrated() > dsp::LoudnessMeter::silence;
    const auto& services = dsp::getStreamingServices();
    for (int i = 0; i < 7; ++i)
    {
        auto r = juce::Rectangle<int> (list.getX(), list.getY() + i * rowHeight, list.getWidth(), rowHeight).toFloat();
        const bool active = proc.getPreviewService() == i;
        if (active || hover == i)
        {
            g.setColour (active ? t.accent.withAlpha (0.22f) : juce::Colours::white.withAlpha (0.05f));
            g.fillRoundedRectangle (r.reduced (0.0f, 2.0f), 7.0f);
        }
        auto row = r.reduced (12.0f, 0.0f);
        g.setFont (st::fonts::medium (13.0f));
        g.setColour (active ? t.text : t.textDim);
        g.drawText (services[(size_t) i].name, row, juce::Justification::centredLeft, false);
        g.setFont (st::fonts::regular (11.5f));
        g.setColour (t.textFaint);
        g.drawText (juce::String ((int) services[(size_t) i].referenceLufs) + " LUFS", row.withTrimmedLeft (130.0f).withWidth (80.0f),
                    juce::Justification::centredLeft, false);

        juce::String value ("-");
        juce::Colour colour = t.textDim;
        if (ready)
        {
            const float pen = dsp::penaltyFor (services[(size_t) i], l.getIntegrated(), l.getTruePeakDb());
            value = (pen > 0.05f ? "+" : "") + juce::String (pen, 1) + " dB";
            colour = pen < -0.05f ? t.danger : (pen > 0.05f ? t.positive.interpolatedWith (juce::Colour (0xff5ee0a5), 0.7f) : t.textDim);
        }
        g.setFont (st::fonts::semibold (13.5f));
        g.setColour (colour);
        g.drawText (value, row, juce::Justification::centredRight, false);
    }

    g.setFont (st::fonts::regular (11.5f));
    g.setColour (t.textDim);
    juce::String msg;
    if (! ready) msg = "Play at least 10 seconds of your track (the values come from LUFS-I and the true peak).";
    else if (proc.getPreviewService() >= 0)
    {
        const float gain = proc.getPreviewGainDb();
        msg = "Previewing " + juce::String (services[(size_t) proc.getPreviewService()].name) + ": playback turned "
            + (gain < 0.0f ? "down " : "up ") + juce::String (std::abs (gain), 1) + " dB. Click again or close to stop.";
    }
    else msg = "Click a service to hear your track at its playback level. Penalties are a check, not a target.";
    g.drawFittedText (msg, status.reduced (4, 0), juce::Justification::centredLeft, 2);
}

} // namespace stmaster
