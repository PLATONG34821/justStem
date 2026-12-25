#include "Widgets.h"

#if JUCE_MAC
#include <CoreGraphics/CoreGraphics.h>
#endif

namespace juststem::ui
{
// ============================================================================ icon button
void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (juce::Colours::white.withAlpha (!isEnabled() ? 0.04f : down ? 0.20f : over ? 0.14f : 0.09f));
    g.fillEllipse (r);
    g.setColour (Palette::panelBorder);
    g.drawEllipse (r, 1.0f);
    drawIcon (g, icon, r.withSizeKeepingCentre (r.getWidth() * 0.34f, r.getHeight() * 0.34f),
              Palette::text.withAlpha (isEnabled() ? 1.0f : 0.3f));
}

// ============================================================================ segment bar
void SegmentBar::setValue (float v)
{
    const float clamped = juce::jlimit (0.0f, maxValue, v);
    if (juce::exactlyEqual (clamped, value)) return;
    value = clamped;
    repaint();
    if (auto* h = getAccessibilityHandler()) h->notifyAccessibilityEvent (juce::AccessibilityEvent::valueChanged);
}

void SegmentBar::change (float v)
{
    setValue (v);
    if (onChange) onChange (value);
}

void SegmentBar::setFromX (float x)
{
    if (getWidth() <= 0) return;
    const float f = juce::jlimit (0.0f, 1.0f, x / (float) getWidth());
    change (std::round (f * segments) / segments * maxValue);
}

bool SegmentBar::keyPressed (const juce::KeyPress& key)
{
    constexpr float step = maxValue / segments;
    const int code = key.getKeyCode();
    if (code == juce::KeyPress::rightKey || code == juce::KeyPress::upKey)
        change (value + step);
    else if (code == juce::KeyPress::leftKey || code == juce::KeyPress::downKey)
        change (value - step);
    else if (code == juce::KeyPress::homeKey)
        change (1.0f);
    else
        return false;
    return true;
}

std::unique_ptr<juce::AccessibilityHandler> SegmentBar::createAccessibilityHandler()
{
    // Read and set in percent of unity gain (100% = as split, up to 150%).
    struct Value final : juce::AccessibilityValueInterface
    {
        explicit Value (SegmentBar& b) : bar (b) {}
        bool isReadOnly() const override { return false; }
        double getCurrentValue() const override { return bar.getValue(); }
        void setValue (double v) override { bar.change ((float) v); }
        juce::String getCurrentValueAsString() const override
        {
            return juce::String (juce::roundToInt (bar.getValue() * 100.0f)) + "%";
        }
        void setValueAsString (const juce::String& s) override
        {
            bar.change (s.retainCharacters ("0123456789.").getFloatValue() / 100.0f);
        }
        AccessibleValueRange getRange() const override
        {
            return { { 0.0, (double) maxValue }, (double) (maxValue / segments) };
        }
        SegmentBar& bar;
    };
    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::slider, juce::AccessibilityActions{},
        juce::AccessibilityHandler::Interfaces{ std::make_unique<Value> (*this) });
}

void SegmentBar::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), 4.0f);
    const float gap = 3.0f, w = (r.getWidth() - gap * (segments - 1)) / segments;
    const int lit = (int) std::round (value / maxValue * segments);
    const int unity = (int) std::round (1.0f / maxValue * segments);
    for (int i = 0; i < segments; ++i)
    {
        const auto seg = juce::Rectangle<float> (r.getX() + (float) i * (w + gap), r.getY(), w, r.getHeight());
        g.setColour (i < lit ? Palette::text.withAlpha (i < unity ? 0.85f : 0.55f)
                             : juce::Colours::white.withAlpha (0.10f));
        g.fillRoundedRectangle (seg, 1.5f);
    }
    // Unity (0 dB) marker.
    g.setColour (Palette::faint);
    const float ux = r.getX() + (float) unity * (w + gap) - gap * 0.5f;
    g.drawLine (ux, r.getY() - 5.0f, ux, r.getBottom() + 5.0f, 1.0f);
    if (hasKeyboardFocus (false)) // where the arrow keys go
    {
        g.setColour (Palette::accentTo.withAlpha (0.8f));
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 4.0f, 1.0f);
    }
}

// ============================================================================ drag handle
namespace
{
bool mouseButtonReallyDown()
{
#if JUCE_MAC
    // JUCE's "realtime" modifiers refresh only the keys on macOS, not the mouse buttons.
    return CGEventSourceButtonState (kCGEventSourceStateCombinedSessionState, kCGMouseButtonLeft);
#else
    return juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown();
#endif
}
} // namespace

void DragHandle::paint (juce::Graphics& g)
{
    const bool enabled = fileExists;
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (juce::Colours::white.withAlpha (enabled ? 0.07f : 0.03f));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (Palette::panelBorder);
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 1.0f);
    const bool grip = icon == &icons::grip();
    const auto area = r.withSizeKeepingCentre (grip ? 12.0f : 14.0f, 14.0f);
    drawIcon (g, *icon, area, enabled ? Palette::text : Palette::faint);
    if (!enabled && !grip) // nothing to drag: crossed out
    {
        g.setColour (Palette::faint);
        g.drawLine ({ area.getBottomLeft().translated (-1.5f, 1.5f), area.getTopRight().translated (1.5f, -1.5f) },
                    1.2f);
    }
}

void DragHandle::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || !fileExists || e.getDistanceFromDragStart() < 4) return;
    // One drag per press, and only while the button is really down: in a plug-in, JUCE gets mouse
    // ups late (macOS), so a stray drag event after the drop would start a second drag, which
    // drops straight away and gives the DAW the file twice (seen in Waveform).
    if (!mouseButtonReallyDown()) return;
    dragging = true;
    const auto given = onDrag ? onDrag (file) : file;
    if (given.existsAsFile())
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ given.getFullPathName() }, false, this);
}

// ============================================================================ stem row
StemRow::StemRow (StemPlayer& p, int i, juce::String n) : player (&p), index (i), name (std::move (n))
{
    for (auto* b : { &muteButton, &soloButton })
    {
        b->setClickingTogglesState (true);
        addAndMakeVisible (*b);
    }
    muteButton.setColour (juce::TextButton::buttonOnColourId, Palette::text);
    soloButton.setColour (juce::TextButton::buttonOnColourId, Palette::highlight);
    muteButton.setTooltip ("Mute");
    soloButton.setTooltip ("Solo");
    // Screen readers would say "M" and "S"; say what and which.
    muteButton.setTitle ("Mute " + name);
    soloButton.setTitle ("Solo " + name);
    volume.setTitle (name + " volume");
    drag.setTitle ("Drag " + name + " onto a track");
    muteButton.onClick = [this]
    {
        player->setMute (index, muteButton.getToggleState());
        repaint();
    };
    soloButton.onClick = [this] { player->setSolo (index, soloButton.getToggleState()); };
    volume.onChange = [this] (float v) { player->setVolume (index, v); };
    addAndMakeVisible (volume);
    addAndMakeVisible (drag);
    addChildComponent (midi);
    refresh();
}

StemRow::StemRow (juce::String n, const juce::Path& i) : name (std::move (n)), icon (&i)
{
    drag.setTitle ("Drag " + name + " onto a track");
    addAndMakeVisible (drag);
}

namespace
{
juce::String inBrackets (const juce::String& note) { return note.isEmpty() ? note : " (" + note + ")"; }
} // namespace

void StemRow::setFile (const juce::File& f, const juce::String& note)
{
    drag.setFile (f);
    drag.setTooltip ("Drag onto a track in your DAW" + inBrackets (note));
    drag.setTitle ("Drag " + name + " onto a track" + inBrackets (note));
}

void StemRow::setMidiFile (const juce::File& f, bool canHaveMidi, const juce::String& note)
{
    midi.setFile (f);
    midi.setVisible (canHaveMidi);
    if (f.existsAsFile() || note.isNotEmpty())
    {
        midi.setTooltip ("Drag the notes (MIDI) onto a track in your DAW" + inBrackets (note));
        midi.setTitle ("Drag " + name + " MIDI onto a track" + inBrackets (note));
    }
    else
    {
        midi.setTooltip ("No MIDI for this stem (it's almost silent, or MIDI was off when the song was split)");
        midi.setTitle ("No MIDI for " + name);
    }
}

void StemRow::setOnDrag (const std::function<juce::File (const juce::File&)>& onDrag)
{
    drag.onDrag = onDrag;
    midi.onDrag = onDrag;
}

void StemRow::refresh()
{
    if (player == nullptr) return;
    muteButton.setToggleState (player->getMute (index), juce::dontSendNotification);
    soloButton.setToggleState (player->getSolo (index), juce::dontSendNotification);
    volume.setValue (player->getVolume (index));
    repaint();
}

void StemRow::paint (juce::Graphics& g)
{
    const bool muted = player != nullptr && player->getMute (index);
    const float cy = (float) getHeight() * 0.5f;
    if (index >= 0)
    {
        g.setColour (Palette::forStem (index).withAlpha (muted ? 0.3f : 1.0f));
        g.fillEllipse (4.0f, cy - 4.0f, 8.0f, 8.0f);
    }
    else if (icon != nullptr)
        drawIcon (g, *icon, { 2.0f, cy - 6.0f, 12.0f, 12.0f }, Palette::dim);

    g.setFont (font (Weight::Regular, 14.0f));
    g.setColour (muted ? Palette::faint : Palette::text);
    g.drawText (name, juce::Rectangle<int> (26, 0, 200, getHeight()), juce::Justification::centredLeft, false);
}

void StemRow::resized()
{
    const int h = std::min (22, getHeight() - 8); // room between the rows
    auto r = getLocalBounds().withSizeKeepingCentre (getWidth(), h);
    drag.setBounds (r.removeFromRight (40));
    if (player == nullptr) return;
    r.removeFromRight (8);
    midi.setBounds (r.removeFromRight (40)); // room kept on every stem row, so the volume bars line up
    r.removeFromLeft (150);                  // name
    r.removeFromRight (24);
    volume.setBounds (r.removeFromRight (std::max (160, r.getWidth() - 110)));
    r.removeFromRight (20);
    soloButton.setBounds (r.removeFromRight (34));
    r.removeFromRight (6);
    muteButton.setBounds (r.removeFromRight (34));
}
} // namespace juststem::ui
