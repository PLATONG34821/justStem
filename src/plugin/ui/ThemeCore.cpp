// Shared by the just plug-ins: edit justAudio/shared/src/plugin/ui/ThemeCore.cpp, then run python3 shared/sync.py.
#include "ThemeCore.h"

#include <BinaryData.h>
#include <algorithm>
#include <cmath>

namespace juststem::ui
{
// ---------------------------------------------------------------------------- fonts
// Shared and released when the last user goes, not at static destruction after the plug-in's fonts are gone.
struct FontCache final
{
    juce::Typeface::Ptr faces[4]{
        juce::Typeface::createSystemTypefaceFor (BinaryData::InterExtraLight_ttf, BinaryData::InterExtraLight_ttfSize),
        juce::Typeface::createSystemTypefaceFor (BinaryData::InterLight_ttf, BinaryData::InterLight_ttfSize),
        juce::Typeface::createSystemTypefaceFor (BinaryData::InterRegular_ttf, BinaryData::InterRegular_ttfSize),
        juce::Typeface::createSystemTypefaceFor (BinaryData::InterSemiBold_ttf, BinaryData::InterSemiBold_ttfSize),
    };
};

struct FontCacheOwner::Lease
{
    juce::SharedResourcePointer<FontCache> resource;
};
FontCacheOwner::FontCacheOwner() : cache (std::make_unique<Lease>()) {}
FontCacheOwner::~FontCacheOwner() = default;

juce::Typeface::Ptr typeface (Weight w)
{
    juce::SharedResourcePointer<FontCache> cache;
    const int idx = std::clamp ((int) w, 0, 3);
    return cache->faces[idx];
}

juce::Font font (Weight w, float size, float tracking)
{
    return juce::Font (juce::FontOptions (typeface (w)).withHeight (size).withKerningFactor (tracking));
}

const juce::String& dot()
{
    static const auto s = juce::String::fromUTF8 ("  \xc2\xb7  ");
    return s;
}

// ---------------------------------------------------------------------------- painting helpers
void paintBackground (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto r = area.toFloat();
    g.setGradientFill (juce::ColourGradient (BasePalette::bgTop, r.getX(), r.getY(), BasePalette::bgBottom, r.getX(),
                                             r.getBottom(), false));
    g.fillRect (r);

    // Soft diagonal reflection band across the dark glass surface.
    juce::Path sheen;
    sheen.startNewSubPath (r.getX() + r.getWidth() * 0.58f, r.getY());
    sheen.lineTo (r.getX() + r.getWidth() * 0.84f, r.getY());
    sheen.lineTo (r.getX() + r.getWidth() * 0.52f, r.getBottom());
    sheen.lineTo (r.getX() + r.getWidth() * 0.26f, r.getBottom());
    sheen.closeSubPath();
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.045f), r.getX() + r.getWidth() * 0.7f,
                                             r.getY(), juce::Colours::white.withAlpha (0.0f),
                                             r.getX() + r.getWidth() * 0.4f, r.getBottom(), false));
    g.fillPath (sheen);
}

void paintPanel (juce::Graphics& g, juce::Rectangle<int> area, float radius)
{
    const auto r = area.toFloat();
    g.setColour (BasePalette::panelFill);
    g.fillRoundedRectangle (r, radius);
    g.setColour (BasePalette::panelBorder);
    g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
}

void paintTabsBox (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto pill = area.toFloat().reduced (0.5f);
    g.setColour (juce::Colours::black.withAlpha (0.24f));
    g.fillRoundedRectangle (pill, pill.getHeight() * 0.5f);
    g.setColour (BasePalette::panelBorder.withMultipliedAlpha (1.6f));
    g.drawRoundedRectangle (pill, pill.getHeight() * 0.5f, 1.0f);
}

static juce::Font wordmarkFont (Weight w) { return font (w, 23.0f, 0.01f); }

juce::Rectangle<int> wordmarkBounds (const juce::String& name, juce::Rectangle<int> row, int centreX)
{
    const float width = juce::GlyphArrangement::getStringWidth (wordmarkFont (Weight::Light), "just") +
                        juce::GlyphArrangement::getStringWidth (wordmarkFont (Weight::SemiBold), name);
    return juce::Rectangle<int> ((int) std::ceil (width) + 4, row.getHeight()).withCentre ({ centreX, row.getCentreY() });
}

void paintWordmark (juce::Graphics& g, const juce::String& name, juce::Rectangle<int> bounds, std::optional<int> baseline)
{
    const auto light = wordmarkFont (Weight::Light), bold = wordmarkFont (Weight::SemiBold);
    const int x = bounds.getX() + 2, y = baseline.value_or (baselineFor (bold, bounds));
    g.setColour (BasePalette::text.withAlpha (0.88f));
    g.setFont (light);
    g.drawSingleLineText ("just", x, y);
    g.setFont (bold);
    g.drawSingleLineText (name, x + juce::roundToInt (juce::GlyphArrangement::getStringWidth (light, "just")), y);
}

void drawIcon (juce::Graphics& g, const juce::Path& icon, juce::Rectangle<float> area, juce::Colour colour)
{
    g.setColour (colour);
    g.fillPath (icon,
                juce::AffineTransform::scale (area.getWidth(), area.getHeight()).translated (area.getX(), area.getY()));
}

// ---------------------------------------------------------------------------- icons (0..1 box)
namespace icons
{
juce::Path phosphor (const char* svgPathData)
{
    auto p = juce::Drawable::parseSVGPath (svgPathData);
    p.applyTransform (juce::AffineTransform::translation (-16.0f, -16.0f).scaled (1.0f / 224.0f));
    return p;
}

const juce::Path& sparkle()
{
    // sparkle (light)
    static const auto p =
        phosphor ("M202.82,114.34l-51.6-19-19-51.6a13.95,13.95,0,0,0-26.22,0l-19,51.6-51.6,19a13.95,13.95,0,0,0,0,26."
                  "22l51.6,19,19,51.6a13.95,13.95,0,0,0,26.22,0l19-51.6,51.6-19a13.95,13.95,0,0,0,0-26.22Zm-57.46,16."
                  "18a6,6,0,0,0-3.56,3.56L121.09,190.3a2,2,0,0,1-3.76,0L96.62,134.08a6,6,0,0,0-3.56-3.56L36.84,111."
                  "81a2,2,0,0,1,0-3.76l56.22-20.71a6,6,0,0,0,3.56-3.56L117.33,27.56a2,2,0,0,1,3.76,0l20.71,56.22a6,6,0,"
                  "0,0,3.56,3.56l56.22,20.71a2,2,0,0,1,0,3.76ZM146,40a6,6,0,0,1,6-6h18V16a6,6,0,0,1,12,0V34h18a6,6,0,0,"
                  "1,0,12H182V64a6,6,0,0,1-12,0V46H152A6,6,0,0,1,146,40ZM242,88a6,6,0,0,1-6,6H226v10a6,6,0,0,1-12,"
                  "0V94H204a6,6,0,0,1,0-12h10V72a6,6,0,0,1,12,0V82h10A6,6,0,0,1,242,88Z");
    return p;
}

const juce::Path& power()
{
    // power (light)
    static const auto p =
        phosphor ("M122,120V48a6,6,0,0,1,12,0v72a6,6,0,0,1-12,0Zm60.7-69.18a6,6,0,0,0-6.52,10.08C194.93,73,206,93.75,"
                  "206,116a78,78,0,0,1-156,0c0-22.25,11.07-43,29.82-55.1a6,6,0,0,0-6.52-10.08C51.23,65.1,38,89.47,38,"
                  "116a90,90,0,0,0,180,0C218,89.47,204.77,65.1,182.7,50.82Z");
    return p;
}

const juce::Path& close()
{
    static const auto p =
        phosphor ("M204.24,195.76a6,6,0,1,1-8.48,8.48L128,136.49,60.24,204.24a6,6,0,0,1-8.48-8.48L119.51,128,51.76,60."
                  "24a6,6,0,0,1,8.48-8.48L128,119.51l67.76-67.75a6,6,0,0,1,8.48,8.48L136.49,128Z");
    return p;
}

const juce::Path& plus()
{
    static const auto p = phosphor ("M222,128a6,6,0,0,1-6,6H134v82a6,6,0,0,1-12,0V134H40a6,6,0,0,1,0-12h82V40a6,6,0,0,"
                                    "1,12,0v82h82A6,6,0,0,1,222,128Z");
    return p;
}

const juce::Path& minus()
{
    static const auto p = phosphor ("M222,128a6,6,0,0,1-6,6H40a6,6,0,0,1,0-12H216A6,6,0,0,1,222,128Z");
    return p;
}

const juce::Path& reset()
{
    // arrow-counter-clockwise (light)
    static const auto p =
        phosphor ("M222,128a94,94,0,0,1-160.47,66.47,6,6,0,0,1,8.49-8.49,82,82,0,1,0,0-115.96L42.49,97.55H88a6,6,0,0,1,"
                  "0,12H28a6,6,0,0,1-6-6V43.55a6,6,0,0,1,12,0V89.06L61.53,61.53A94,94,0,0,1,222,128Z");
    return p;
}

const juce::Path& redo()
{
    static const auto p = []
    {
        auto r = reset();
        r.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f).translated (1.0f, 0.0f));
        return r;
    }();
    return p;
}

const juce::Path& trash()
{
    // trash (light)
    static const auto p =
        phosphor ("M216,50H174V40a22,22,0,0,0-22-22H104A22,22,0,0,0,82,40V50H40a6,6,0,0,0,0,12H50V208a14,14,0,0,0,14,"
                  "14H192a14,14,0,0,0,14-14V62h10a6,6,0,0,0,0-12ZM94,40a10,10,0,0,1,10-10h48a10,10,0,0,1,10,"
                  "10V50H94ZM194,208a2,2,0,0,1-2,2H64a2,2,0,0,1-2-2V62H194ZM110,104v64a6,6,0,0,1-12,0V104a6,6,0,0,1,12,"
                  "0Zm48,0v64a6,6,0,0,1-12,0V104a6,6,0,0,1,12,0Z");
    return p;
}
} // namespace icons
} // namespace juststem::ui
