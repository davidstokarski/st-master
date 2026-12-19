#pragma once
#include "../PluginProcessor.h"
#include "Style.h"

namespace stmaster
{

/** The panel on the right, smoked glass: In, GR and Out peak meters (stereo bars on the display's dB scale, held peak
    values on top, an output clip light that stays lit; click a meter to reset it) and, slid open with the tab on its left
    edge, the loudness readings (LUFS-I, LUFS-S, True peak, Range LU, Dynamics dB; click one to restart the measurement)
    with the Loudness Penalty button.

    It draws its own glass and shadow (a cached picture: nothing that moves lies behind it, so there is nothing to
    frost), and each frame only the bars that moved are painted. The shadow may reach past the component's bounds. */
class MeterPanel : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit MeterPanel (StMasterProcessor&);

    static constexpr float metersWidth = 172.8f, loudnessWidth = 147.2f;
    /** Current width (animated between collapsed and open). */
    float getPanelWidth() const noexcept { return metersWidth + loudnessWidth * open.current; }
    bool isLoudnessOpen() const noexcept { return open.target > 0.5f; }
    void setLoudnessOpen (bool, bool animate = true);
    std::function<void()> onPenalty;
    std::function<void()> onWidthChanged;

    /** dB -> y mapping shared with the display (so meter levels line up with its scale). */
    std::function<float (float)> dbToY;

    void tick (double dt);
    void loudnessChanged() { repaintReadings(); }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    bool hitTest (int x, int y) override;

    juce::Rectangle<float> getPanelBox() const;
    juce::Rectangle<float> getTab() const;

private:
    struct PenaltyButton : public juce::Button
    {
        PenaltyButton() : juce::Button ("Loudness Penalty") {}
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    };

    StMasterProcessor& proc;
    struct Bar { float level = -100.0f, hold = -100.0f; double holdAge = 0.0; };
    struct Meter
    {
        std::array<Bar, 2> bars;
        float maxDb = -100.0f;
        bool clipped = false;
        std::array<int, 6> shown {};   // what was painted last, in steps the eye can tell apart
    };
    Meter in, gr, out;
    st::Animated open, tabLit;
    std::array<st::Animated, 5> readingLit;
    PenaltyButton penaltyButton;
    int hoverReading = -1;
    bool hoverTab = false;
    std::array<int, 5> shownReadings {};

    juce::Image glass;                 // shadow, tint and edge at the window's pixel scale
    juce::Rectangle<float> glassBox;
    float glassScale = 0.0f;

    juce::Rectangle<float> meterArea (int index) const;   // 0 in, 1 gr, 2 out (bars + caption + readout)
    juce::Rectangle<float> readingArea (int index) const; // 0..4
    std::array<juce::String, 5> readings() const;
    void repaintReadings();
    void updateLevel (Meter&, const std::array<float, 2>& db, double dt, bool reduction);
    bool looksDifferent (Meter&) const;
    void paintGlass (juce::Graphics&);
    void paintTab (juce::Graphics&);
    void paintMeter (juce::Graphics&, const Meter&, juce::Rectangle<float> area, const juce::String& caption, bool reduction);
    void paintReadings (juce::Graphics&);
};

} // namespace stmaster
