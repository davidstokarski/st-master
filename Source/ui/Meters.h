#pragma once
#include "../PluginProcessor.h"
#include "Style.h"

namespace stmaster
{

/** The panel on the right: IN, GR and OUT peak meters (stereo bars on the display's dB scale, held peak values on
    top, an output clip light that stays lit; click a meter to reset it) and, slid open with the tab on its left edge,
    the loudness readings (LUFS-I, LUFS-S, TRUE PEAK, RANGE LU, DYNAMICS DB; click one to restart the measurement)
    with the Loudness Penalty button. */
class MeterPanel : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit MeterPanel (StMasterProcessor&);

    static constexpr float metersWidth = 132.0f, loudnessWidth = 184.0f;
    /** Current width (animated between collapsed and open). */
    float getPanelWidth() const noexcept { return metersWidth + loudnessWidth * open.current; }
    bool isLoudnessOpen() const noexcept { return open.target > 0.5f; }
    void setLoudnessOpen (bool, bool animate = true);
    std::function<void()> onPenalty;
    std::function<void()> onWidthChanged;

    /** dB -> y mapping shared with the display (so meter levels line up with its scale). */
    std::function<float (float)> dbToY;

    void tick (double dt);
    void loudnessChanged() { repaint(); }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    bool hitTest (int x, int y) override;

    juce::Rectangle<float> getPanelBox() const;
    juce::Rectangle<float> getTab() const;

private:
    StMasterProcessor& proc;
    struct Bar { float level = -100.0f, hold = -100.0f; double holdAge = 0.0; };
    struct Meter { std::array<Bar, 2> bars; float maxDb = -100.0f; bool clipped = false; };
    Meter in, gr, out;
    st::Animated open;
    st::PillButton penaltyButton { "Loudness Penalty" };
    int hoverReading = -1;
    bool hoverTab = false;
    juce::String lastLoudnessText;

    juce::Rectangle<float> meterArea (int index) const;   // 0 in, 1 gr, 2 out (bars + caption + readout)
    juce::Rectangle<float> readingArea (int index) const; // 0..4
    void updateLevel (Meter&, const std::array<float, 2>& db, double dt, bool reduction);
    void paintMeter (juce::Graphics&, const Meter&, juce::Rectangle<float> area, const juce::String& caption, bool reduction);
};

} // namespace stmaster
