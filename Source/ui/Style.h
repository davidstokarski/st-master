#pragma once
#include "../Params.h"

namespace stmaster::style
{

/** ST Master's identity: the family's near-black graphite in the silk style, warm white (Theme::accent) for everything
    you set (knobs, threshold line, lit footer keys), purple (grColour) for gain reduction, a grey waveform.
    Called once from the processor constructor. */
void applyTheme();

/** The window backdrop: violet haze rising from the bottom of the display, near-black at the top, vignette. */
void paintBackdrop (juce::Graphics&, juce::Rectangle<float> area);

/** Footer tray: dark, rounded top corners, faint violet fade and a faded top edge light. */
void paintTray (juce::Graphics&, juce::Rectangle<float> area);

/** Translucent glass box for floating panels (knob tray, meter panel), with a tapered top-edge light. */
void paintGlass (juce::Graphics&, juce::Rectangle<float> box, float radius = 14.0f, float opacity = 1.0f);

juce::Colour waveTop();      // light grey: top of the waveform fill
juce::Colour waveBottom();   // mid grey: bottom of the waveform fill
juce::Colour grColour();     // gain reduction (purple)
juce::Colour grColour2();    // deep reduction (the same purple)
juce::Colour thresholdColour();

} // namespace stmaster::style
