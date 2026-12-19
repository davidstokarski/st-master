#include "Style.h"

namespace stmaster::style
{

void applyTheme()
{
    // The same graphite as the rest of the family, in ST Comp's and ST Split's two hues: warm white for everything you
    // set, purple for what is taken away.
    auto& t = st::Theme::get();
    t.style = st::Theme::Style::silk;             // smoked glass, lifted tabs, open knob outlines, sentence case
    t.displayTop  = juce::Colour (0xff27252c);
    t.displayGlow = juce::Colour (0xff3b3a43);
    t.bg0 = juce::Colour (0xff111013);
    t.bg1 = juce::Colour (0xff18171b);
    t.bg2 = juce::Colour (0xff1f1e23);
    t.bg3 = juce::Colour (0xff29282e);
    t.bg4 = juce::Colour (0xff36353c);
    t.stroke = juce::Colour (0xff36353b);
    t.strokeSoft = juce::Colour (0xff201f24);
    t.highlight = juce::Colour (0x12ffffff);
    t.glassPanel = juce::Colour (0xa8292830);
    t.text = juce::Colour (0xffeeedf1);
    t.textDim = juce::Colour (0xffa3a1aa);
    t.textFaint = juce::Colour (0xff8f8d97);
    t.spectrum = juce::Colour (0xffd9d7e0);       // waveform and level meters
    t.curve = juce::Colour (0xfff4f1f8);
    t.accent = juce::Colour (0xffe6dccd);         // warm white: knobs, threshold, lit footer keys
    t.accent2 = juce::Colour (0xffe6dccd);
    t.danger = juce::Colour (0xffe9857c);         // over the ceiling, turned down by a service
    t.positive = juce::Colour (0xff5b9bf0);
    t.warning = juce::Colour (0xffd8d04f);
}

juce::Colour waveTop()         { return juce::Colour (0xffd9d7e0); }
juce::Colour waveBottom()      { return juce::Colour (0xff8d8b96); }
juce::Colour grColour()        { return juce::Colour (0xffa873f2); }
juce::Colour grColour2()       { return grColour(); }
juce::Colour thresholdColour() { return st::Theme::get().accent; }

juce::Colour dialWell() { const auto& t = st::Theme::get(); return t.bg0.interpolatedWith (t.bg1, 0.25f); }
juce::Colour dialTick() { const auto& t = st::Theme::get(); return t.silkTick.interpolatedWith (t.bg0, 0.15f); }

void paintBackdrop (juce::Graphics& g, juce::Rectangle<float> r, float headerHeight, float footerHeight)
{
    const auto& t = st::Theme::get();
    const float top = r.getY() + headerHeight, bottom = r.getBottom() - footerHeight;
    juce::ColourGradient base (t.displayTop, 0.0f, top, t.silkWell, 0.0f, bottom, false);
    base.addColour (0.42, t.bg1);
    base.addColour (0.75, t.bg0);
    g.setGradientFill (base);
    g.fillRect (r);

    const auto strip = t.bg0.interpolatedWith (t.bg1, 0.7f);
    g.setGradientFill (juce::ColourGradient (t.bg1.interpolatedWith (t.bg2, 0.4f), 0.0f, r.getY(), strip, 0.0f, top, false));
    g.fillRect (r.withBottom (top));
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRect (r.getX(), top, r.getWidth(), 0.8f);

    g.setColour (strip);
    g.fillRect (r.withTop (bottom));
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillRect (r.getX(), bottom, r.getWidth(), 0.8f);
}

void paintGlass (juce::Graphics& g, juce::Rectangle<float> box, float radius, float opacity)
{
    const auto& t = st::Theme::get();
    st::paint::softShadow (g, box, radius, 14.0f, 0.5f * opacity);
    juce::ColourGradient tint (t.silkCap.brighter (0.06f).withAlpha (0.6f * opacity), 0.0f, box.getY(), t.bg0.withAlpha (0.82f * opacity), 0.0f, box.getBottom(), false);
    tint.addColour (0.45, t.bg1.interpolatedWith (t.bg2, 0.6f).withAlpha (0.73f * opacity));
    g.setGradientFill (tint);
    g.fillRoundedRectangle (box, radius);

    juce::ColourGradient edge (juce::Colours::white.withAlpha (0.3f * opacity), 0.0f, box.getY(), juce::Colours::white.withAlpha (0.14f * opacity), 0.0f, box.getBottom(), false);
    edge.addColour (0.3, juce::Colours::white.withAlpha (0.12f * opacity));
    g.setGradientFill (edge);
    g.drawRoundedRectangle (box.reduced (0.45f), radius - 0.45f, 0.9f);
}

void strokeArc (juce::Graphics& g, juce::Point<float> c, float radius, float from, float to, float width)
{
    if (to < from) std::swap (from, to);
    to = juce::jmax (to, from + 0.35f / radius);
    juce::Path p;
    p.addCentredArc (c.x, c.y, radius, radius, 0.0f, from, to, true);
    g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void addRadial (juce::Path& p, juce::Point<float> c, float angle, float r0, float r1)
{
    p.startNewSubPath (c.getPointOnCircumference (r0, angle));
    p.lineTo (c.getPointOnCircumference (r1, angle));
}

void paintKnobFace (juce::Graphics& g, juce::Point<float> c, float radius, float lift)
{
    const auto& t = st::Theme::get();
    const auto light = juce::Colours::white.withAlpha (lift);
    g.setGradientFill (juce::ColourGradient (t.silkFaceTop.withAlpha (0.96f).overlaidWith (light), c.x, c.y - radius,
                                             t.silkFace.withAlpha (0.96f).overlaidWith (light), c.x, c.y + radius, false));
    g.fillEllipse (juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (c));
    g.setColour (t.silkOutline);
    strokeArc (g, c, radius, -knobTravel - 0.0175f, knobTravel + 0.0175f, 1.04f);
}

void textOn (juce::Graphics& g, const juce::String& text, const juce::Font& font, float centreX, float baseline)
{
    const float w = st::fonts::stringWidth (font, text);
    juce::GlyphArrangement ga;
    ga.addLineOfText (font, text, centreX - w * 0.5f, baseline);
    ga.draw (g);
}

} // namespace stmaster::style
