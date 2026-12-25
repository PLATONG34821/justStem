#pragma once

#include "ThemeCore.h"

/** justStem's colours, icons, buttons and LookAndFeel, on top of the shared just look (ThemeCore.h). */
namespace juststem::ui
{
struct Palette : BasePalette
{
    /** Muted per-stem colours (vocals, drums, bass, guitar, piano, other). */
    static juce::Colour forStem (int index);
};

/** Takes `w` off the right of `r` and puts `c` there, `w` x `h`, centred vertically (the round icon buttons). */
inline void placeRight (juce::Rectangle<int>& r, juce::Component& c, int w, int h)
{
    c.setBounds (r.removeFromRight (w).withSizeKeepingCentre (w, h));
}

/** The card of an overlay (Storage, a new version), over the dimmed window. */
constexpr float overlayRadius = 18.0f;
inline juce::Colour overlayColour() { return Palette::bgTop.darker (0.25f); }
void paintOverlay (juce::Graphics&, juce::Rectangle<int> card);

namespace icons
{
const juce::Path& note();
const juce::Path& fileImport(); // choose a file
const juce::Path& split();      // a prism splitting light: start the split
const juce::Path& open();       // a box with an arrow out of it: open a saved song
const juce::Path& layers();
const juce::Path& play();
const juce::Path& pause();
const juce::Path& folder();
const juce::Path& download();
const juce::Path& grip();      // dots
const juce::Path& pianoKeys(); // drag a stem's MIDI
const juce::Path& copy();
const juce::Path& drive(); // storage: a stack of disks
const juce::Path& paste(); // clipboard
} // namespace icons

/** The usual pill button, with an optional line icon before its text (icon only when the text is empty). */
class PillButton final : public juce::TextButton
{
public:
    explicit PillButton (const juce::String& text = {}, juce::Path iconPath = {})
        : juce::TextButton (text), icon (std::move (iconPath))
    {
    }
    const juce::Path& getIcon() const { return icon; }
    /** Width that fits the icon and text at `height` (a circle when there's no text). */
    int idealWidth (int height) const;
    /** Draw the icon larger (or smaller) than usual, e.g. for the round buttons inside the link box. */
    float iconScale = 1.0f;

private:
    juce::Path icon;
};

class DashboardLookAndFeel final : private FontCacheOwner, public juce::LookAndFeel_V4
{
public:
    DashboardLookAndFeel();
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int height) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override
    {
        return 5;
    } // the seek knob; keeps the track close to its bounds
    void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int thumbStart,
                        int thumbSize, bool over, bool down) override;

    /** Pixel width of a ToggleButton's switch plus its label. */
    static int toggleWidth (const juce::ToggleButton&);
};
} // namespace juststem::ui
