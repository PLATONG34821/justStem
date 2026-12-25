// Shared by the just plug-ins: edit justAudio/shared/src/plugin/ui/ThemeButtons.cpp, then run python3 shared/sync.py.
#include "ThemeButtons.h"

#include <algorithm>
#include <cmath>

namespace juststem::ui
{
static juce::Font pillFont (int height)
{
    return capsFont (std::min (buttonMetrics.pillMaxText, (float) height * buttonMetrics.pillScale));
}
static float pillIconSize (int height)
{
    return std::min (14.0f, std::round ((float) height * buttonMetrics.pillScale));
}

int PillButton::idealWidth (int height) const
{
    if (getButtonText().isEmpty()) return height;
    const float textW = juce::GlyphArrangement::getStringWidth (pillFont (height), getButtonText().toUpperCase());
    const float iconW = icon.isEmpty() ? 0.0f : pillIconSize (height) * iconScale + buttonMetrics.pillIconGap;
    return (int) std::ceil (textW + iconW) +
           2 * std::max (buttonMetrics.pillMinPadding, height / 2 - buttonMetrics.pillPaddingTrim);
}

void TabButton::paintButton (juce::Graphics& g, bool over, bool)
{
    const bool on = getToggleState();
    const auto r = getLocalBounds().toFloat().reduced (buttonMetrics.tabInset);
    if (on || over)
    {
        g.setColour (juce::Colours::white.withAlpha (on ? 0.14f : 0.04f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    }
    g.setFont (capsFont (buttonMetrics.tabText));
    g.setColour (on ? BasePalette::text : over ? BasePalette::dim.brighter (0.3f) : BasePalette::dim);
    g.drawText (getButtonText().toUpperCase(), getLocalBounds(), juce::Justification::centred, false);
}

DashboardLookAndFeel::DashboardLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, BasePalette::bgBottom);
    setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    setColour (juce::TextButton::buttonOnColourId, BasePalette::accentTo);
    setColour (juce::TextButton::textColourOffId, BasePalette::text);
    setColour (juce::TextButton::textColourOnId, BasePalette::bgBottom);
    setColour (juce::Label::textColourId, BasePalette::text);
    setColour (juce::ToggleButton::textColourId, BasePalette::dim);
    setColour (juce::TooltipWindow::backgroundColourId, BasePalette::bgTop);
    setColour (juce::TooltipWindow::textColourId, BasePalette::text);
}

juce::Typeface::Ptr DashboardLookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    // Fonts created without a typeface (text editors, tooltips, menus) use Inter too.
    if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName())
        return typeface (f.isBold() ? Weight::SemiBold : Weight::Regular);
    return LookAndFeel_V4::getTypefaceForFont (f);
}

void DashboardLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base,
                                                 bool over, bool down)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const float radius = r.getHeight() * 0.5f;
    auto fill = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (!b.isEnabled()) fill = fill.withMultipliedAlpha (0.4f);
    g.setColour (fill);
    g.fillRoundedRectangle (r, radius);

    if (!b.getToggleState() && base.getAlpha() < 40)
    {
        g.setColour (BasePalette::panelBorder.withMultipliedAlpha (over ? 2.5f : 1.6f));
        g.drawRoundedRectangle (r, radius, 1.0f);
    }
    if (down)
    {
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRoundedRectangle (r, radius);
    }
}

juce::Font DashboardLookAndFeel::getTextButtonFont (juce::TextButton&, int height) { return pillFont (height); }

void DashboardLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const auto f = getTextButtonFont (b, b.getHeight());
    g.setFont (f);
    auto c = b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId);
    if (!b.isEnabled()) c = c.withMultipliedAlpha (0.4f);
    g.setColour (c);
    const auto text = b.getButtonText().toUpperCase();

    auto* pill = dynamic_cast<PillButton*> (&b);
    if (pill == nullptr || pill->getIcon().isEmpty())
    {
        g.drawText (text, b.getLocalBounds(), juce::Justification::centred, false);
        return;
    }

    // Icon then text, centred together.
    const float h = (float) b.getHeight();
    const float iconS = std::round (pillIconSize (b.getHeight()) * pill->iconScale);
    const float textW = text.isEmpty() ? 0.0f : juce::GlyphArrangement::getStringWidth (f, text);
    const float gap = text.isEmpty() ? 0.0f : buttonMetrics.pillIconGap;
    const float x = std::round (((float) b.getWidth() - (iconS + gap + textW)) * 0.5f);
    drawIcon (g, pill->getIcon(), { x, std::round ((h - iconS) * 0.5f), iconS, iconS }, c);
    if (textW > 0)
    {
        g.setColour (c);
        g.drawText (text, juce::Rectangle<float> (x + iconS + gap, 0.0f, textW + 6.0f, h),
                    juce::Justification::centredLeft, false);
    }
}

void DashboardLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool, bool)
{
    // A small switch, then the label.
    auto r = b.getLocalBounds().toFloat();
    const auto sw = r.removeFromLeft (30.0f).withSizeKeepingCentre (28.0f, 16.0f);
    const bool on = b.getToggleState();
    const float alphaMul = b.isEnabled() ? 1.0f : 0.35f;
    g.setColour ((on ? BasePalette::accentTo.withAlpha (0.85f) : juce::Colours::white.withAlpha (0.10f))
                     .withMultipliedAlpha (alphaMul));
    g.fillRoundedRectangle (sw, 8.0f);
    g.setColour ((on ? BasePalette::bgBottom : BasePalette::dim).withMultipliedAlpha (alphaMul));
    g.fillEllipse (on ? sw.getRight() - 14.0f : sw.getX() + 2.0f, sw.getY() + 2.0f, 12.0f, 12.0f);

    g.setColour ((on ? BasePalette::text : BasePalette::dim).withMultipliedAlpha (alphaMul));
    const auto f = capsFont (buttonMetrics.toggleText);
    g.setFont (f);
    r = r.withTrimmedLeft (buttonMetrics.toggleGap);
    // Right-aligned, the label is nudged by the letter spacing after its last letter so it ends flush.
    if (buttonMetrics.toggleTextRight) r = r.translated (f.getHeight() * capsTracking, 0.0f);
    g.drawText (b.getButtonText().toUpperCase(), r,
                buttonMetrics.toggleTextRight ? juce::Justification::centredRight : juce::Justification::centredLeft,
                false);
}

int DashboardLookAndFeel::toggleWidth (const juce::ToggleButton& b)
{
    const float textW =
        juce::GlyphArrangement::getStringWidth (capsFont (buttonMetrics.toggleText), b.getButtonText().toUpperCase());
    const float slack = buttonMetrics.toggleTextRight ? 0.0f : 4.0f; // keeps left-aligned text clear of the edge
    return (int) (30.0f + buttonMetrics.toggleGap + slack) + (int) std::ceil (textW);
}
} // namespace juststem::ui
