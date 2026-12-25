// Shared by the just plug-ins: edit justAudio/shared/src/plugin/ui/ThemeButtons.h, then run python3 shared/sync.py.
#pragma once

#include "ThemeCore.h"

#include <utility>

namespace juststem::ui
{
/** Sizes a plug-in can set for its window: its Theme.cpp defines `buttonMetrics`. */
struct ButtonMetrics
{
    // Pill buttons: the text and the icon scale with the button's height.
    float pillScale = 0.40f, pillMaxText = 11.5f, pillIconGap = 7.0f;
    int pillMinPadding = 13, pillPaddingTrim = 2; // each side: half the height less the trim, at least the minimum
    // Switches: the label's size and distance from the switch, and whether it ends at the button's right edge.
    float toggleText = 10.5f, toggleGap = 6.0f;
    bool toggleTextRight = false;
    // Tabs: the label's size, and how far the selected pill stays inside the box behind the tabs.
    float tabText = 10.3f, tabInset = 2.5f;
};
extern const ButtonMetrics buttonMetrics;

/** The usual pill button, with an optional line icon before its text (icon only when the text is empty). */
class PillButton final : public juce::TextButton
{
public:
    explicit PillButton (const juce::String& text = {}, juce::Path iconPath = {})
        : juce::TextButton (text), icon (std::move (iconPath))
    {
    }

    void setIcon (juce::Path p)
    {
        icon = std::move (p);
        repaint();
    }
    const juce::Path& getIcon() const { return icon; }

    /** Width that fits the icon and text at `height` (a circle when there's no text). */
    int idealWidth (int height) const;

    /** Draw the icon larger (or smaller) than usual, e.g. for a round button inside a text box. */
    float iconScale = 1.0f;

private:
    juce::Path icon;
};

/** One segment of a segmented control: spaced uppercase text, a filled inner pill when selected (toggle state).
    The editor draws the box behind all the segments (paintTabsBox). */
class TabButton final : public juce::Button
{
public:
    explicit TabButton (const juce::String& name) : juce::Button (name) {}
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

class DashboardLookAndFeel : private FontCacheOwner, public juce::LookAndFeel_V4
{
public:
    DashboardLookAndFeel();
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int height) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;

    /** Pixel width of a ToggleButton's switch plus its label. */
    static int toggleWidth (const juce::ToggleButton&);
};
} // namespace juststem::ui
