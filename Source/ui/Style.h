#pragma once
#include "../Params.h"

namespace stmaster::style
{

/** ST Master's identity: the shared ST tokens recoloured near-black graphite with a deep violet cast, a violet accent
    (the waveform, rims, lit footer keys), red gain reduction (Theme::danger) and a warm gold threshold line.
    Called once from the processor constructor. */
void applyTheme();

/** The window backdrop: violet haze rising from the bottom of the display, near-black at the top, vignette. */
void paintBackdrop (juce::Graphics&, juce::Rectangle<float> area);

/** Footer tray: dark, rounded top corners, faint violet fade and a faded top edge light. */
void paintTray (juce::Graphics&, juce::Rectangle<float> area);

/** Translucent glass box for floating panels (knob tray, meter panel), with a tapered top-edge light. */
void paintGlass (juce::Graphics&, juce::Rectangle<float> box, float radius = 14.0f, float opacity = 1.0f);

juce::Colour waveTop();      // light lavender: top of the waveform fill
juce::Colour waveBottom();   // deep violet: bottom of the waveform fill
juce::Colour grColour();     // gain reduction (red)
juce::Colour grColour2();    // deep reduction (orange)
juce::Colour thresholdColour();

} // namespace stmaster::style
