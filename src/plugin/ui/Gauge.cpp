// Shared by the just plug-ins: edit justAudio/shared/src/plugin/ui/Gauge.cpp, then run python3 shared/sync.py.
#include "Gauge.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace juststem::ui
{
bool Gauge::State::operator== (const State& o) const
{
    const auto rest = [] (const State& s)
    { return std::tie (s.slots, s.activeSlot, s.glow, s.warn, s.caption, s.value, s.unit); };
    return std::abs (fraction - o.fraction) < 0.002 && std::abs (peakFraction - o.peakFraction) < 0.003 &&
           rest (*this) == rest (o);
}

void Gauge::set (State s)
{
    if (s == state) return;
    state = std::move (s);
    setTitle ((state.caption + ": " + state.value + " " + state.unit).trim()); // what a screen reader says
    repaint();
}

Gauge::Layout Gauge::layout() const
{
    const auto bounds = getLocalBounds().toFloat();
    Layout l;
    l.size = std::min (bounds.getWidth(), bounds.getHeight());
    l.outer = bounds.withSizeKeepingCentre (l.size, l.size).reduced (4.0f);
    l.disc = l.outer.reduced (l.size * 0.14f);
    const auto& d = l.disc;
    l.caption = { d.getX(), d.getY() + d.getHeight() * 0.18f, d.getWidth(), l.size * 0.06f };
    l.value = d.withSizeKeepingCentre (d.getWidth() * style.valueWidth, l.size * 0.25f);
    l.unit = { d.getX(), l.outer.getCentreY() + l.size * 0.13f, d.getWidth(), l.size * 0.07f };
    return l;
}

Gauge::Lines Gauge::lines() const
{
    const auto l = layout();
    return { l.caption.getCentreY(), l.value.getCentreY(), l.unit.getCentreY() };
}

void Gauge::paint (juce::Graphics& g)
{
    const auto l = layout();
    const float size = l.size;
    const auto& outer = l.outer;
    const auto& disc = l.disc;
    const auto c = outer.getCentre();

    // Outer hairline ring and a darker inner disc with a soft rim.
    if (state.glow)
    {
        g.setColour (BasePalette::live.withAlpha (0.10f));
        g.drawEllipse (outer.expanded (1.5f), 3.0f);
    }
    g.setColour (state.glow ? BasePalette::accentTo.withAlpha (0.35f) : BasePalette::hairline);
    g.drawEllipse (outer, 1.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d1e21), c.x, c.y - disc.getHeight() * 0.5f,
                                             juce::Colour (0xff121315), c.x, c.y + disc.getHeight() * 0.5f, false));
    g.fillEllipse (disc);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.drawEllipse (disc, 1.0f);

    // The arc: its track, then the value on it.
    const float arcR = (outer.getWidth() * 0.5f) - size * 0.07f;
    const float thickness = size * 0.045f;
    const auto strokeArc = [&] (float from, float to, float width, juce::PathStrokeType::EndCapStyle ends)
    {
        juce::Path p;
        p.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, from, to, true);
        g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, ends));
    };
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    strokeArc (dialStart, dialEnd, thickness, juce::PathStrokeType::butt);
    if (style.ticks)
    {
        g.setColour (juce::Colours::white.withAlpha (0.14f));
        for (int t = 0; t <= 6; ++t)
        {
            const float angle = juce::jmap ((float) t / 6.0f, dialStart, dialEnd), r = arcR + thickness * 0.65f;
            g.drawLine ({ c.getPointOnCircumference (r, angle), c.getPointOnCircumference (r + 2.5f, angle) }, 1.0f);
        }
    }

    const auto fill = state.warn
                          ? dialGradient (outer, BasePalette::accentTo.interpolatedWith (BasePalette::warn, 0.45f),
                                          BasePalette::warn)
                          : dialGradient (outer, BasePalette::accentFrom, BasePalette::accentTo);
    if (state.slots > 0)
    {
        // A faint dot per place, and the active place as a lit segment.
        const float step = (dialEnd - dialStart) / (float) state.slots;
        g.setColour (juce::Colours::white.withAlpha (0.22f));
        for (int i = 0; i < state.slots; ++i)
        {
            const auto p = c.getPointOnCircumference (arcR, dialStart + step * ((float) i + 0.5f));
            g.fillEllipse (juce::Rectangle<float> (thickness * 0.3f, thickness * 0.3f).withCentre (p));
        }
        if (juce::isPositiveAndBelow (state.activeSlot, state.slots))
        {
            const float a0 = dialStart + step * (float) state.activeSlot + 0.02f, a1 = a0 + step - 0.04f;
            g.setColour (BasePalette::accentTo.withAlpha (0.18f)); // soft glow
            strokeArc (a0, a1, thickness * 2.2f, juce::PathStrokeType::rounded);
            g.setGradientFill (fill);
            strokeArc (a0, a1, thickness, juce::PathStrokeType::rounded);
        }
    }
    else if (state.fraction > 0.002)
    {
        const float end = std::max (dialStart + 0.015f, dialAngle ((float) std::min (1.0, state.fraction)));
        if (state.glow)
        {
            g.setColour (BasePalette::accentTo.withAlpha (0.14f));
            strokeArc (dialStart, end, thickness * 1.9f, juce::PathStrokeType::butt);
        }
        g.setGradientFill (fill);
        strokeArc (dialStart, end, thickness, juce::PathStrokeType::butt);
    }
    if (state.peakFraction > 0.01)
    {
        const float angle = dialAngle ((float) std::min (1.0, state.peakFraction)), half = thickness * 0.55f;
        g.setColour (BasePalette::text.withAlpha (0.65f));
        g.drawLine ({ c.getPointOnCircumference (arcR - half, angle), c.getPointOnCircumference (arcR + half, angle) },
                    1.5f);
    }

    // Caption (a long one shrinks to stay inside the disc at that height), big value, unit.
    const auto caption = state.caption.toUpperCase();
    auto captionFont = capsFont (size * 0.04f);
    const float maxW = disc.getWidth() * 0.80f;
    if (const float w = juce::GlyphArrangement::getStringWidth (captionFont, caption); w > maxW)
        captionFont = capsFont (size * 0.04f * std::max (0.7f, maxW / w));
    g.setColour (BasePalette::dim);
    g.setFont (captionFont);
    g.drawText (caption, l.caption, juce::Justification::centred, true);
    g.setColour (BasePalette::text);
    g.setFont (font (Weight::ExtraLight, size * style.valueText));
    g.drawFittedText (state.value, l.value.toNearestInt(), juce::Justification::centred, 1, 0.6f);
    g.setColour (BasePalette::dim);
    g.setFont (font (Weight::Light, size * style.unitText));
    g.drawText (state.unit, l.unit, juce::Justification::centred, false);
}
} // namespace juststem::ui
