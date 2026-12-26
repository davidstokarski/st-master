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
    frost). Only the bars are drawn in every frame: the words, slots and readings are pictures that are kept while they
    stay the same, because the moving display beside the panel has the window draw all of it again. The shadow may reach
    past the component's bounds. */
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
    void loudnessChanged() { refreshReadings(); }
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
        st::StillPicture<std::pair<bool, bool>> still;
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
    std::array<int, 5> measured { -1000000 };   // in hundredths, what `shownReadings` was written from
    struct Readings
    {
        std::array<juce::String, 5> text;
        bool over = false;                     // the true peak is above 0 dB
        bool operator== (const Readings&) const = default;
    };
    Readings shownReadings;

    juce::Image glass;                 // shadow, tint and edge at the window's pixel scale
    juce::Rectangle<float> glassBox;
    float glassScale = 0.0f;

    // what stands still for longer, each with everything it depends on
    struct MetersState
    {
        juce::Rectangle<float> box;
        std::array<juce::String, 3> held;
        std::array<bool, 3> over, clipped;
        bool operator== (const MetersState&) const = default;
    };
    struct ReadingsState
    {
        juce::Rectangle<float> box;
        float open;
        Readings readings;
        std::array<float, 5> lit;
        bool operator== (const ReadingsState&) const = default;
    };
    struct TabState
    {
        juce::Rectangle<float> tab;
        float lit;
        bool open;
        bool operator== (const TabState&) const = default;
    };
    st::StillPicture<TabState> stillTab;
    st::StillPicture<MetersState> stillMeters;
    st::StillPicture<ReadingsState> stillReadings;

    juce::Rectangle<float> meterArea (int index) const;   // 0 in, 1 gr, 2 out (bars + caption + readout)
    juce::Rectangle<float> readingArea (int index) const; // 0..4
    void refreshReadings();
    void repaintReadings();
    void updateLevel (Meter&, const std::array<float, 2>& db, double dt, bool reduction);
    bool looksDifferent (Meter&) const;
    void paintGlass (juce::Graphics&);
    void paintTab (juce::Graphics&);
    static juce::String heldText (const Meter&, bool reduction);
    std::pair<float, float> barsTopAndBottom (juce::Rectangle<float> area) const;
    static juce::Rectangle<float> barAt (juce::Rectangle<float> area, int channel, float top, float bottom);
    void paintSlots (juce::Graphics&, const Meter&, juce::Rectangle<float> area, const juce::String& caption, bool reduction) const;
    void paintBars (juce::Graphics&, const Meter&, juce::Rectangle<float> area, bool reduction) const;
    void paintReadings (juce::Graphics&) const;
};

} // namespace stmaster
