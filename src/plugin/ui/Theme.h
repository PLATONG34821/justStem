#pragma once

#include "ThemeButtons.h"

/** justStem's colours and icons, on top of the shared just look (ThemeCore.h). */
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

/** The shared look, plus the seek bar, the link box and the Storage list's scroll bar. */
class StemLookAndFeel final : public DashboardLookAndFeel
{
public:
    StemLookAndFeel();
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override { return 5; } // keeps the seek track close to its bounds
    void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int thumbStart,
                        int thumbSize, bool over, bool down) override;
};
} // namespace juststem::ui
