#pragma once
#include "../Params.h"

namespace stmaster::style
{

/** ST Master's identity: the family's near-black graphite in the silk style, warm white (Theme::accent) for everything
    you set (knobs, threshold line, lit footer keys), purple (grColour) for gain reduction, a grey waveform.
    Called once from the processor constructor. */
void applyTheme();

/** The whole window behind everything: neutral graphite, lighter at the top, with the header and footer strips. */
void paintBackdrop (juce::Graphics&, juce::Rectangle<float> window, float headerHeight, float footerHeight);

/** A sheet of smoked glass that does not blur (meter panel): soft shadow, dark tint, edge lit from above. */
void paintGlass (juce::Graphics&, juce::Rectangle<float> box, float radius = 16.0f, float opacity = 1.0f);

/** Face of a knob on glass: dark, with a thin outline that is open at the bottom. `lift` lightens it (hover, drag). */
void paintKnobFace (juce::Graphics&, juce::Point<float> centre, float radius, float lift = 0.0f);

/** Knob travel: -140..+140 degrees from 12 o'clock. */
constexpr float knobTravel = 140.0f * juce::MathConstants<float>::pi / 180.0f;
inline float knobAngle (float normalised) { return knobTravel * (2.0f * normalised - 1.0f); }
/** An arc with round ends (angles from 12 o'clock); a dot when both ends meet. */
void strokeArc (juce::Graphics&, juce::Point<float> centre, float radius, float from, float to, float width);
/** A short radial mark. */
void addRadial (juce::Path&, juce::Point<float> centre, float angle, float r0, float r1);

/** Writes one line centred on x, standing on `baseline`. */
void textOn (juce::Graphics&, const juce::String&, const juce::Font&, float centreX, float baseline);

juce::Colour waveTop();      // light grey: top of the waveform fill
juce::Colour waveBottom();   // mid grey: bottom of the waveform fill
juce::Colour grColour();     // gain reduction (purple)
juce::Colour grColour2();    // deep reduction (the same purple)
juce::Colour thresholdColour();
juce::Colour dialWell();     // the darkest round surface, around the centre dial
juce::Colour dialTick();     // its unlit ticks

} // namespace stmaster::style
