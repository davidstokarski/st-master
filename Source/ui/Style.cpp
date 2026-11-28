#include "Style.h"

namespace stmaster::style
{

void applyTheme()
{
    // Graphite with a violet cast: a mastering tool, violet for the identity, red for what it takes away.
    auto& t = st::Theme::get();
    t.bg0 = juce::Colour (0xff08070c);
    t.bg1 = juce::Colour (0xff0e0c14);
    t.bg2 = juce::Colour (0xff15121d);
    t.bg3 = juce::Colour (0xff1e1a28);
    t.bg4 = juce::Colour (0xff2a2536);
    t.stroke = juce::Colour (0xff2a2534);
    t.strokeSoft = juce::Colour (0xff17141e);
    t.highlight = juce::Colour (0x12ffffff);
    t.displayTop = juce::Colour (0xff130f1d);
    t.displayGlow = juce::Colour (0xff4a2a8a);   // violet light
    t.glassPanel = juce::Colour (0xb8171322);
    t.knobLight = juce::Colour (0xffbdb9c6);
    t.knobDark = juce::Colour (0xff6b6776);
    t.buttonTop = juce::Colour (0xff57525f);
    t.buttonBottom = juce::Colour (0xff3d3946);
    t.text = juce::Colour (0xffefecf6);
    t.textDim = juce::Colour (0xffa9a3b8);
    t.textFaint = juce::Colour (0xff6c667b);
    t.accent = juce::Colour (0xffa26bff);        // violet
    t.accent2 = juce::Colour (0xffd7b8ff);       // lavender
    t.spectrum = juce::Colour (0xffb9aed4);
    t.curve = juce::Colour (0xffefe6ff);
    t.danger = juce::Colour (0xffff5a4c);        // gain reduction
    t.positive = juce::Colour (0xff6fb8ff);
    t.warning = juce::Colour (0xffffcf5c);       // threshold line
}

juce::Colour waveTop()         { return juce::Colour (0xffd9b8ff); }
juce::Colour waveBottom()      { return juce::Colour (0xff5a2fb8); }
juce::Colour grColour()        { return st::Theme::get().danger; }
juce::Colour grColour2()       { return juce::Colour (0xffff9a3c); }
juce::Colour thresholdColour() { return juce::Colour (0xfff2c46b); }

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
