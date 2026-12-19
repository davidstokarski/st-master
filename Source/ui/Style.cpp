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

void paintBackdrop (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto& t = st::Theme::get();
    juce::ColourGradient base (t.bg0, r.getCentreX(), r.getY(), t.displayTop, r.getCentreX(), r.getBottom(), false);
    base.addColour (0.55, t.bg1);
    g.setGradientFill (base);
    g.fillRect (r);

    auto pool = [&] (juce::Point<float> c, float radius, juce::Colour col, float alpha)
    {
        juce::ColourGradient rg (col.withAlpha (alpha), c.x, c.y, col.withAlpha (0.0f), c.x + radius, c.y, true);
        g.setGradientFill (rg);
        g.fillRect (r);
    };
    pool ({ r.getX() + r.getWidth() * 0.32f, r.getBottom() + r.getHeight() * 0.05f }, r.getWidth() * 0.62f, t.displayGlow, 0.34f);
    pool ({ r.getRight() - r.getWidth() * 0.12f, r.getY() + r.getHeight() * 0.3f }, r.getWidth() * 0.3f, t.displayGlow, 0.10f);

    juce::ColourGradient vignette (juce::Colours::transparentBlack, r.getCentreX(), r.getY() + r.getHeight() * 0.5f,
                                   juce::Colours::black.withAlpha (0.4f), r.getX() - r.getWidth() * 0.05f, r.getY() + r.getHeight() * 0.5f, true);
    g.setGradientFill (vignette);
    g.fillRect (r);
}

void paintTray (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto& t = st::Theme::get();
    juce::Path bar;
    bar.addRoundedRectangle (r.getX() + 6.0f, r.getY(), r.getWidth() - 12.0f, r.getHeight() + 20.0f, 16.0f, 16.0f, true, true, false, false);
    g.setGradientFill (juce::ColourGradient (t.bg2.withAlpha (0.94f), 0.0f, r.getY(), t.bg0.withAlpha (0.97f), 0.0f, r.getBottom(), false));
    g.fillPath (bar);
    g.saveState();
    g.reduceClipRegion (bar);
    g.setGradientFill (juce::ColourGradient (t.displayGlow.withAlpha (0.16f), r.getCentreX(), r.getY(),
                                             t.displayGlow.withAlpha (0.0f), r.getCentreX() + r.getWidth() * 0.45f, r.getY(), true));
    g.fillRect (r);
    g.restoreState();
    st::paint::fadedLine (g, { r.getX() + 24.0f, r.getY() + 0.5f }, { r.getRight() - 24.0f, r.getY() + 0.5f },
                          juce::Colours::white.withAlpha (0.10f), 1.0f, 0.18f);
}

void paintGlass (juce::Graphics& g, juce::Rectangle<float> box, float radius, float opacity)
{
    st::paint::softShadow (g, box, radius, 10.0f, 0.45f * opacity);
    g.setColour (st::Theme::get().glassPanel.withMultipliedAlpha (opacity));
    g.fillRoundedRectangle (box, radius);
    g.setColour (juce::Colours::white.withAlpha (0.04f * opacity));
    g.drawRoundedRectangle (box.reduced (0.5f), radius, 1.0f);
    juce::ColourGradient edge (juce::Colours::white.withAlpha (0.0f), box.getX(), 0.0f, juce::Colours::white.withAlpha (0.0f), box.getRight(), 0.0f, false);
    edge.addColour (0.3, juce::Colours::white.withAlpha (0.13f * opacity));
    edge.addColour (0.7, juce::Colours::white.withAlpha (0.13f * opacity));
    g.setGradientFill (edge);
    g.fillRect (box.getX() + radius, box.getY() + 0.5f, box.getWidth() - 2.0f * radius, 1.0f);
}

} // namespace stmaster::style
