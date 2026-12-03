// Shared by the just plug-ins: edit justAudio/shared/src/plugin/ui/ThemeCore.h, then run python3 shared/sync.py.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/** The just look, shared by every plug-in: a dark automotive-dashboard style. Charcoal gradient with a
    diagonal glass sheen, translucent panels with hairline borders, thin type (Inter, embedded so it's the
    same on every OS), Phosphor thin line icons, and colour used only as small accents.
    Each plug-in's Theme.h adds its own colours, icons, buttons and LookAndFeel on top. */
namespace juststem::ui
{
struct BasePalette
{
    static inline const juce::Colour bgTop{ 0xff2c2d30 }, bgBottom{ 0xff141517 }, panelFill{ 0x0bffffff },
        panelBorder{ 0x1affffff }, hairline{ 0x14ffffff }, text{ 0xffeeeeef }, dim{ 0xff9a9ca1 }, faint{ 0xff5f6268 },
        accentFrom{ 0xff2c5a99 }, accentTo{ 0xffa8cbf2 }, // the blue gauge arc
        highlight{ 0xffffd23f },                          // small yellow accents (solo)
        warn{ 0xffe9a23b }, bad{ 0xffe5534b };
};

enum class Weight
{
    ExtraLight,
    Light,
    Regular,
    SemiBold
};

class FontCacheOwner
{
public:
    FontCacheOwner();
    ~FontCacheOwner();
private:
    struct Lease;
    std::unique_ptr<Lease> cache;
};

/** The embedded Inter face for a weight. */
juce::Typeface::Ptr typeface (Weight);

/** Inter at a weight and size, with optional letter spacing (kerning factor, e.g. 0.12). */
juce::Font font (Weight, float size, float tracking = 0.0f);

/** Letter spacing of the caps style. Spaced text has this much extra space after its last letter, which
    right-aligned or centred caps text makes up for. */
constexpr float capsTracking = 0.14f;

/** Small uppercase label style used for headings ("TEMPO", "SOURCE"). */
inline juce::Font capsFont (float size = 11.5f) { return font (Weight::Regular, size, capsTracking); }

/** How far below a line's centre a single line of text in `f` sits on its baseline, so it looks centred. */
inline float baselineOffset (const juce::Font& f) { return (f.getAscent() - f.getDescent()) * 0.5f; }

/** The baseline that centres one line of `f` vertically in `row`. */
inline int baselineFor (const juce::Font& f, juce::Rectangle<int> row)
{
    return juce::roundToInt ((float) row.getCentreY() + baselineOffset (f));
}

/** Charcoal gradient + diagonal glass sheen. */
void paintBackground (juce::Graphics&, juce::Rectangle<int> area);

/** Icons as filled shapes in a 0..1 box (draw them with drawIcon): Phosphor Icons (MIT, phosphoricons.com),
    Light weight unless noted. */
namespace icons
{
/** A Phosphor icon (256 x 256 view box) mapped to the 0..1 box, cropped to its 16..240 drawing area.
        Parse once and keep the result (icons are drawn in paint calls and on timers). */
juce::Path phosphor (const char* svgPathData);

const juce::Path& sparkle(); // AI / Learn
const juce::Path& power();   // Bypass
const juce::Path& close();
const juce::Path& plus();
const juce::Path& minus();
const juce::Path& reset(); // Undo / Reset
const juce::Path& redo();
const juce::Path& trash();
} // namespace icons

/** Fill an icon path scaled to fit `area`. */
void drawIcon (juce::Graphics&, const juce::Path& icon, juce::Rectangle<float> area, juce::Colour);
} // namespace juststem::ui
