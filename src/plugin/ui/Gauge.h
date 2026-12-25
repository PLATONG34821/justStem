// Shared by the just plug-ins: edit justAudio/shared/src/plugin/ui/Gauge.h, then run python3 shared/sync.py.
#pragma once

#include "ThemeCore.h"

namespace juststem::ui
{
/** Text sizes as a share of the gauge's size (`valueWidth`: of the disc's), and whether the arc has tick marks. */
struct GaugeStyle
{
    float valueText = 0.22f, valueWidth = 0.50f, unitText = 0.055f;
    bool ticks = false;
};

/** The big dial: a 270° arc (blue gradient) around a big thin number, with a caption above and a unit below. */
class Gauge final : public juce::Component
{
public:
    struct State
    {
        double fraction = 0.0;          // how much of the arc is filled, 0..1
        double peakFraction = 0.0;      // a mark on the arc (0: none)
        int slots = 0, activeSlot = -1; // slots > 0: the arc is this many places with one lit, for a value
                                        // that isn't an amount (the key's place on the Camelot wheel)
        bool glow = false;              // the plug-in is moving the value itself (Auto-Ride)
        bool warn = false;              // an amber arc
        juce::String caption, value{ "--" }, unit;

        bool operator== (const State&) const; // equal when it looks the same
    };

    explicit Gauge (const GaugeStyle& s = {}) : style (s) {}

    /** Repaints only when something changed (it's set many times a second). */
    void set (State);
    void paint (juce::Graphics&) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::staticText);
    }

    /** Vertical centres of the caption, value and unit lines, in the gauge's own coordinates,
        so text beside the gauge can line up with them. */
    struct Lines
    {
        float caption, value, unit;
    };
    Lines lines() const;

private:
    /** Where everything goes, for paint() and lines(). */
    struct Layout
    {
        float size;
        juce::Rectangle<float> outer, disc, caption, value, unit;
    };
    Layout layout() const;

    const GaugeStyle style;
    State state;
};
} // namespace juststem::ui
