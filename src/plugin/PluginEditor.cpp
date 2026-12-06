#include "PluginEditor.h"
#include "../io/AudioFiles.h"
#include "../io/YouTube.h"
#include "Text.h"

using namespace juststem;
using namespace juststem::ui;

namespace
{
constexpr int windowW = 900, windowH = 620, margin = 28, gaugeSize = 204;

// The "justStem" wordmark (light "just", bold "Stem") and the song title share the top bar's baseline.
juce::Font wordmarkLight() { return font (Weight::Light, 23.0f, 0.01f); }
juce::Font wordmarkBold() { return font (Weight::SemiBold, 23.0f, 0.01f); }
int wordmarkWidth()
{
    return (int) std::ceil (juce::GlyphArrangement::getStringWidth (wordmarkLight(), "just") +
                            juce::GlyphArrangement::getStringWidth (wordmarkBold(), "Stem"));
}
int topBaseline (juce::Rectangle<int> row) { return baselineFor (SongTitle::textFont(), row); }

/** A readout: small caption, big light value, one dim line under it, each on the matching line of the
    gauge beside it (`lines` in editor coordinates). */
void paintReadout (juce::Graphics& g, juce::Rectangle<int> r, Gauge::Lines lines, const juce::String& caption,
                   const juce::String& value, const juce::String& detail, juce::Justification just, bool hasValue)
{
    const auto line = [&r] (float centreY, int h)
    { return r.withHeight (h).withCentre ({ r.getCentreX(), juce::roundToInt (centreY) }); };
    g.setColour (Palette::dim);
    g.setFont (capsFont());
    g.drawText (caption, line (lines.caption, 22), just, false);
    g.setColour (hasValue ? Palette::text : Palette::faint);
    g.setFont (font (Weight::Light, 34.0f));
    g.drawText (value, line (lines.value, 50), just, false);
    g.setColour (Palette::dim);
    g.setFont (font (Weight::Regular, 13.0f));
    g.drawText (detail, line (lines.unit, 22), just, false);
}
} // namespace

// ============================================================================ setup
justStemEditor::justStemEditor (justStemProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    setLookAndFeel (&lnf);

    linkBox.setTextToShowWhenEmpty ("Paste a YouTube link", Palette::faint); // dropping a song is hinted below
    linkBox.setFont (font (Weight::Regular, 14.0f));
    linkBox.setIndents (0, 0); // the border (see resized) keeps scrolled text off the box's edges
    linkBox.setJustification (juce::Justification::centredLeft);
    linkBox.onReturnKey = [this] { startFromInput(); };
    linkBox.onEscapeKey = [this]
    {
        if (keyPressed (juce::KeyPress (juce::KeyPress::escapeKey))) return;
        if (wantInput) showInput (false);
    };
    linkBox.onTextChange = [this]
    { refreshPasteButton(); }; // Paste only while the box is empty, so it never covers a link
    addAndMakeVisible (linkBox);
    // Many hosts take Cmd/Ctrl+V before the plug-in sees it, so pasting needs a button.
    pasteButton.setName ("Paste");
    pasteButton.setTooltip ("Paste a link from the clipboard");
    pasteButton.onClick = [this]
    {
        linkBox.setText (juce::SystemClipboard::getTextFromClipboard().trim(), false);
        refreshPasteButton();
        linkBox.grabKeyboardFocus();
        linkBox.moveCaretToEnd();
    };
    addAndMakeVisible (pasteButton); // after linkBox, so it sits on top of the box's right end
    newSongButton.setTooltip ("Split another song (this one stays saved)");
    newSongButton.onClick = [this] { showInput (true); };
    closeInputButton.setTooltip ("Back to the open song");
    cancelButton.setTooltip ("Cancel");
#if JUCE_MAC
    revealButton.setTooltip ("Show the stems in Finder");
#elif JUCE_WINDOWS
    revealButton.setTooltip ("Show the stems in Explorer");
#else
    revealButton.setTooltip ("Show the stems' folder");
#endif
    closeInputButton.onClick = [this] { showInput (false); };
    addChildComponent (newSongButton);
    addChildComponent (closeInputButton);

    splitButton.setColour (juce::TextButton::buttonColourId, Palette::text);
    splitButton.setColour (juce::TextButton::textColourOffId, Palette::bgBottom);
    splitButton.onClick = [this] { startFromInput(); };
    splitButton.setTooltip ("Split into stems");
    for (auto* b : { &splitButton, &pasteButton, &chooseButton })
        b->iconScale = 1.3f;
    chooseButton.onClick = [this] { chooseFile(); };
    chooseButton.setTooltip ("Choose an audio file");
    cancelButton.onClick = [this] { proc.cancelJob(); };
    addAndMakeVisible (splitButton);
    addAndMakeVisible (chooseButton);
    hqToggle.setClickingTogglesState (true);
    hqToggle.setColour (juce::TextButton::buttonOnColourId, Palette::accentTo);
    hqToggle.setColour (juce::TextButton::textColourOnId, Palette::bgBottom);
    hqToggle.onClick = [this] { proc.setHQ (hqToggle.getToggleState()); };
    hqToggle.setTooltip ("Higher-quality split with BS-RoFormer: cleaner stems, especially guitar and piano, "
                         "about 4x slower (downloads ~350 MB once on first use; non-commercial use)");
    addChildComponent (hqToggle);
    midiToggle.setClickingTogglesState (true);
    midiToggle.setColour (juce::TextButton::buttonOnColourId, Palette::accentTo);
    midiToggle.setColour (juce::TextButton::textColourOnId, Palette::bgBottom);
    midiToggle.onClick = [this] { proc.setMidi (midiToggle.getToggleState()); };
    midiToggle.setTooltip (
        "Also make MIDI of the vocals, bass, guitar, piano and other stems with Transkun, "
        "to drag onto DAW tracks (adds about a minute per song; downloads ~60 MB once on first use)");
    addChildComponent (midiToggle);
    addChildComponent (cancelButton);
    copyLogButton.setName ("Copy log");
    copyLogButton.setTooltip ("Copy the log to the clipboard");
    copyLogButton.onClick = [this] { copyLog(); };
    addChildComponent (copyLogButton);

    addAndMakeVisible (gauge);

    for (int i = 0; i < numStems; ++i)
        addChildComponent (rows.add (new StemRow (proc.player(), i, text::stemLabel (stemOrder[(size_t) i]))));
    addChildComponent (rows.add (new StemRow ("Full mix", icons::note())));
    addChildComponent (rows.add (new StemRow ("Instrumental", icons::layers())));
    revealButton.onClick = [this]
    {
        if (auto s = proc.getSong()) s->folder.revealToUser();
    };
    saveAllButton.onClick = [this] { saveAll(); };
    addChildComponent (revealButton);
    addChildComponent (saveAllButton);
    // Icon-only buttons get names (tooltips for people, names for tools/uitest).
    storageButton.setName ("Storage");
    transposeDown.setName ("Transpose down");
    transposeUp.setName ("Transpose up");
    newSongButton.setName ("New song");
    closeInputButton.setName ("Back to song");
    storageButton.setTooltip ("Storage: see how much space justStem uses and free it");
    storageButton.onClick = [this] { showStorage(); };
    addAndMakeVisible (storageButton);
    updateButton.setName ("Update");
    // Filled in the gauge's light blue (the other pills are outlines) so it stands out.
    updateButton.setColour (juce::TextButton::buttonColourId, Palette::accentTo);
    updateButton.setColour (juce::TextButton::textColourOffId, Palette::bgBottom);
    updateButton.onClick = [] { juststem::UpdateCheck::releasePage().launchInDefaultBrowser(); };
    addChildComponent (updateButton); // shown by timerCallback once the check finds a newer release

    // Icon-only buttons have no text for screen readers to say: give them short titles (their
    // tooltips are read as help after them).
    linkBox.setTitle ("YouTube link");
    const std::pair<juce::Button*, const char*> titles[]{
        { &pasteButton, "Paste" },
        { &splitButton, "Split" },
        { &chooseButton, "Choose file" },
        { &newSongButton, "New song" },
        { &closeInputButton, "Back to song" },
        { &cancelButton, "Cancel" },
        { &revealButton, "Show stems folder" },
        { &saveAllButton, "Save all stems" },
        { &storageButton, "Storage" },
        { &transposeDown, "Transpose down" },
        { &transposeUp, "Transpose up" },
        { &copyButton, "Copy chord chart" },
        { &copyLogButton, "Copy log" },
    };
    for (const auto& [button, title] : titles)
        button->setTitle (title);
    for (auto* t : { &tempoText, &loudText })
        addAndMakeVisible (t);

    stemsTab.onClick = [this] { showChords (false); };
    chordsTab.onClick = [this] { showChords (true); };
    // A plug-in can't move the DAW's playhead, so while following the DAW, seeking happens in the DAW.
    chordView.onSeek = [this] (double t)
    {
        if (!proc.player().followsHost()) proc.player().seek (t);
    };
    transposeDown.onClick = [this] { proc.setTranspose (proc.getTranspose() - 1); };
    transposeUp.onClick = [this] { proc.setTranspose (proc.getTranspose() + 1); };
    transposeDown.setTooltip ("Transpose the chords and the preview down a semitone");
    transposeUp.setTooltip ("Transpose the chords and the preview up a semitone");
    copyButton.setTooltip ("Copy the chord chart as text");
    copyButton.onClick = [this] { copyChords(); };
    for (auto* c : std::initializer_list<juce::Component*>{ &stemsTab, &chordsTab, &chordView, &transposeDown,
                                                            &transposeUp, &copyButton })
        addChildComponent (c);

    addChildComponent (songTitle);
    addChildComponent (playerBar);

    setSize (windowW, windowH);
    proc.updates().start(); // not before: see UpdateCheck::start
    proc.addChangeListener (this);
    refreshAll();
    startTimerHz (30);
}

justStemEditor::~justStemEditor()
{
    stopTimer();
    proc.removeChangeListener (this);
    setLookAndFeel (nullptr);
}

// ============================================================================ layout
void justStemEditor::resized()
{
    auto r = getLocalBounds().reduced (margin, 0).withTrimmedTop (12).withTrimmedBottom (
        16); // fits 720p screens with window chrome

    // Top bar: song title (or the link box) on the left, "justStem" centred over the gauge, buttons on the right.
    auto top = r.removeFromTop (40);
    topRow = top;
    wordmarkArea =
        juce::Rectangle<int> (wordmarkWidth() + 4, top.getHeight()).withCentre ({ getWidth() / 2, top.getCentreY() });
    storageButton.setBounds (top.removeFromRight (40));
    top.removeFromRight (10);
    if (updateButton.isVisible())
    {
        updateButton.setBounds (top.removeFromRight (updateButton.idealWidth (40)));
        top.removeFromRight (8);
    }
    if (inputShown())
    {
        if (closeInputButton.isVisible()) // back to the song: where New song was, the same size
        {
            closeInputButton.setBounds (top.removeFromRight (newSongButton.idealWidth (40)));
            top.removeFromRight (8);
        }
        for (auto* toggle : { &hqToggle, &midiToggle })
            if (toggle->isVisible())
            {
                toggle->setBounds (top.removeFromRight (64));
                top.removeFromRight (8);
            }
    }
    else
    {
        newSongButton.setBounds (top.removeFromRight (newSongButton.idealWidth (40)));
        top.removeFromRight (16);
    }
    // The name needs room on both sides; when the buttons reach it (e.g. a narrow layout) it's left out.
    if (top.getRight() < wordmarkArea.getRight() + 16) wordmarkArea = {};
    // The link box and the song title end in line with the left edge of the gauge below.
    const int gaugeLeft = getWidth() / 2 - gaugeSize / 2;
    const auto left = top.withRight (
        juce::jmin (top.getRight(), gaugeLeft, wordmarkArea.isEmpty() ? top.getRight() : wordmarkArea.getX() - 16));
    if (inputShown())
    {
        auto box = left;
        linkBox.setBounds (box);
        // Split, then Paste and Choose file, inside the box's right end (those two only while it's empty, see refreshPasteButton).
        constexpr int b = 32; // round icon buttons, nearly the box's height
        auto inBox = box.withTrimmedRight (4);
        placeRight (inBox, splitButton, b, b);
        linkBox.setBorder ({ 0, 22, 0, b + 12 }); // text starts in from the left and stops before Split
        inBox.removeFromRight (6);
        placeRight (inBox, pasteButton, b, b);
        inBox.removeFromRight (6);
        placeRight (inBox, chooseButton, b, b);
        songTitle.setBounds ({});
    }
    else
        songTitle.setBounds (left);
    // The gauge tucks up under the top bar: its ring only comes near the bar in the middle, below "justStem".
    r.setTop (r.getY() - 6);

    auto readouts = r.removeFromTop (gaugeSize);
    gauge.setBounds (readouts.withSizeKeepingCentre (gaugeSize, gaugeSize));
    tempoArea = readouts.removeFromLeft ((readouts.getWidth() - gaugeSize) / 2 - 20);
    loudArea = readouts.removeFromRight (tempoArea.getWidth());
    tempoText.setBounds (tempoArea);
    loudText.setBounds (loudArea);

    // The player only shows with a song open; otherwise the log / drop hint gets its space.
    const bool busy = proc.isBusy();
    const bool player = visibleSong() != nullptr;
    playerBar.setBounds (player ? r.removeFromBottom (36) : juce::Rectangle<int>());
    if (player) r.removeFromBottom (8);
    r.removeFromTop (10);
    stemsHeader = r.removeFromTop (30);
    stemsArea = r;

    auto header = stemsHeader;
    const auto placePill = [&header] (PillButton& b) { placeRight (header, b, b.idealWidth (26), 26); };
    if (busy)
    {
        placePill (cancelButton); // on the right of the LOG heading
        header.removeFromRight (8);
    }
    if (copyLogButton.isVisible()) placePill (copyLogButton);
    // Stems | Chords as a segmented control, the same height as the other buttons.
    tabsArea = header.removeFromLeft (184).withSizeKeepingCentre (184, 26);
    {
        auto t = tabsArea;
        stemsTab.setBounds (t.removeFromLeft (t.getWidth() / 2));
        chordsTab.setBounds (t);
    }
    if (transposeUp.isVisible()) // a song is open
    {
        if (chordsShown)
            placePill (copyButton);
        else
        {
            placePill (saveAllButton);
            header.removeFromRight (8);
            placePill (revealButton);
        }

        // Transpose centred under the gauge.
        auto t = juce::Rectangle<int> (148, header.getHeight())
                     .withCentre ({ gauge.getBounds().getCentreX(), header.getCentreY() });
        transposeDown.setBounds (t.removeFromLeft (30).withSizeKeepingCentre (30, 26));
        transposeUp.setBounds (t.removeFromRight (30).withSizeKeepingCentre (30, 26));
        transposeArea = t;
    }
    chordView.setBounds (stemsArea.withTrimmedTop (6));
    if (storagePanel != nullptr) storagePanel->setBounds (getLocalBounds());
    if (updatePopup != nullptr) updatePopup->setBounds (getLocalBounds());

    // The six stems, then the mixes made from them (Full mix, Instrumental) in a box of their own,
    // which reaches out into the margin so the rows inside stay in line with the stems.
    auto list = stemsArea;
    constexpr int groupGap = 6;
    const int rowH = (list.getHeight() - groupGap) / rows.size();
    // The stems that get MIDI first (vocals, bass, guitar, piano, other), then drums. Only the layout
    // changes: rows[i] stays stemOrder[i], the index projects save each stem's settings under.
    constexpr int shownOrder[]{ 0, 2, 3, 4, 5, 1 };
    for (const int i : shownOrder)
        rows[i]->setBounds (list.removeFromTop (rowH));
    list.removeFromTop (groupGap);
    for (int i = numStems; i < rows.size(); ++i)
        rows[i]->setBounds (list.removeFromTop (rowH));
    mixesBox = rows[numStems]->getBounds().getUnion (rows.getLast()->getBounds()).expanded (12, 0);
}

// ============================================================================ painting
void justStemEditor::paint (juce::Graphics& g)
{
    paintBackground (g, getLocalBounds());
    const bool busy = proc.isBusy();
    const auto song = visibleSong();

    // "justStem", on the song title's baseline (see SongTitle).
    const int baseline = topBaseline (topRow);
    if (!wordmarkArea.isEmpty())
    {
        const int x = wordmarkArea.getX() + 2;
        g.setColour (Palette::text.withAlpha (0.85f));
        g.setFont (wordmarkLight());
        g.drawSingleLineText ("just", x, baseline);
        g.setFont (wordmarkBold());
        g.drawSingleLineText (
            "Stem", x + juce::roundToInt (juce::GlyphArrangement::getStringWidth (wordmarkLight(), "just")), baseline);
    }
    // An error, in red in the free space above TEMPO (while working, progress is on the gauge and in the log).
    if (!busy && proc.lastError().isNotEmpty())
    {
        // Under the link box, lined up with the text in it (above TEMPO when the box isn't showing).
        auto area = tempoArea.withBottom (gauge.getY() + juce::roundToInt (gauge.lines().caption) - 18);
        if (linkBox.isVisible())
            area = linkBox.getBounds()
                       .withTop (linkBox.getBottom() + 8)
                       .withBottom (area.getBottom())
                       .withTrimmedLeft (22)
                       .withTrimmedRight (16);
        g.setColour (Palette::bad);
        g.setFont (font (Weight::Regular, 12.5f));
        g.drawFittedText (proc.lastError(), area, juce::Justification::topLeft, 3, 0.9f);
    }

    // Tempo and loudness, either side of the gauge (which shows the key), on the gauge's text lines.
    auto lines = gauge.lines();
    for (auto* y : { &lines.caption, &lines.value, &lines.unit })
        *y += (float) gauge.getY();
    if (song != nullptr)
    {
        const auto& a = song->analysis;
        // The detected tempo octave is a guess, so offer half and double time too. 0: none found (too
        // short, or no beat).
        if (a.tempo.bpm > 0)
            paintReadout (g, tempoArea, lines, "TEMPO", text::bpm (a.tempo.bpm) + " BPM",
                          "half " + text::bpm (a.tempo.bpm / 2) + juce::String::fromUTF8 ("  \xc2\xb7  ") + "double " +
                              text::bpm (a.tempo.bpm * 2),
                          juce::Justification::centredLeft, true);
        else
            paintReadout (g, tempoArea, lines, "TEMPO", "--", "not found", juce::Justification::centredLeft, false);
        auto loudDetail = a.loudness.truePeakDb
                              ? juce::String (*a.loudness.truePeakDb, 1) + " dBTP"
                              : "peak " + juce::String (a.loudness.samplePeakDb, 1) + " dBFS";
        if (a.loudness.loudnessRangeLu)
            loudDetail += juce::String::fromUTF8 ("  \xc2\xb7  ") +
                          juce::String (*a.loudness.loudnessRangeLu, 1) + " LU LRA";
        paintReadout (g, loudArea, lines, "LOUDNESS", juce::String (a.loudness.integratedLufs, 1) + " LUFS",
                      loudDetail, juce::Justification::centredRight, true);
    }
    else
    {
        paintReadout (g, tempoArea, lines, "TEMPO", "--", "", juce::Justification::centredLeft, false);
        paintReadout (g, loudArea, lines, "LOUDNESS", "--", "", juce::Justification::centredRight, false);
    }

    if (rows[numStems]->isVisible())
    {
        g.setColour (juce::Colours::white.withAlpha (0.035f));
        g.fillRoundedRectangle (mixesBox.toFloat(), 10.0f);
        g.setColour (Palette::panelBorder);
        g.drawRoundedRectangle (mixesBox.toFloat().reduced (0.5f), 10.0f, 1.0f);
    }

    // The lower area shows the stems, or the processing log while working (and after an error).
    const auto log = proc.jobLog();
    const bool showLog = busy || (song == nullptr && !log.isEmpty());
    g.setColour (Palette::dim);
    g.setFont (capsFont());
    if (!stemsTab.isVisible())
    {
        // No heading over the empty list before a song is open.
        if (showLog || song != nullptr)
            g.drawText (showLog ? "LOG" : "STEMS", stemsHeader, juce::Justification::centredLeft, false);
    }
    else
    {
        const auto pill = tabsArea.toFloat().reduced (0.5f);
        g.setColour (juce::Colours::black.withAlpha (0.22f));
        g.fillRoundedRectangle (pill, pill.getHeight() * 0.5f);
        g.setColour (Palette::panelBorder.withMultipliedAlpha (1.6f));
        g.drawRoundedRectangle (pill, pill.getHeight() * 0.5f, 1.0f);
    }
    if (transposeUp.isVisible())
    {
        const int t = proc.getTranspose();
        g.setColour (t != 0 ? Palette::text : Palette::dim);
        g.setFont (font (Weight::Regular, 13.0f));
        g.drawText ("Transpose " + juce::String (t > 0 ? "+" : "") + juce::String (t), transposeArea,
                    juce::Justification::centred, false);
    }

    if (showLog)
    {
        // Newest line at the bottom unless scrolled up; the current step brightest.
        constexpr int lineH = 19;
        auto area = stemsArea.reduced (0, 8);
        const int fit = std::max (1, area.getHeight() / lineH);
        const int maxScroll = std::max (0, log.size() - fit);
        const int scroll = std::clamp (logScroll, 0, maxScroll);
        const int first = maxScroll - scroll;
        const int end = std::min (log.size(), first + fit);
        g.setFont (font (Weight::Regular, 12.5f));
        auto y = area.getY();
        for (int i = first; i < end; ++i, y += lineH)
        {
            const bool last = i == log.size() - 1;
            g.setColour (log[i].contains ("Error:") ? Palette::bad : last ? Palette::text : Palette::dim);
            g.drawText (log[i], area.getX(), y, area.getWidth(), lineH, juce::Justification::centredLeft, true);
        }
    }
    else if (song == nullptr)
    {
        g.setColour (Palette::faint);
        g.setFont (font (Weight::Light, 16.0f));
        g.drawText ("Drop a song anywhere in this window", stemsArea, juce::Justification::centred, false);
    }
}

void justStemEditor::paintOverChildren (juce::Graphics& g)
{
    if (!dropHover) return;
    const auto r = getLocalBounds().toFloat().reduced (10.0f);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRoundedRectangle (r, 18.0f);
    g.setColour (Palette::accentTo.withAlpha (0.8f));
    g.drawRoundedRectangle (r, 18.0f, 1.5f);
    g.setColour (Palette::text);
    g.setFont (font (Weight::Light, 26.0f));
    g.drawText ("Drop to split this song", r, juce::Justification::centred, false);
}

// ============================================================================ state
void justStemEditor::refreshAll()
{
    const bool busy = proc.isBusy();
    const auto song = visibleSong();
    if (busy) wantInput = false; // a new song is on its way; show it when it's done

    const bool input = inputShown();
    for (auto* c : std::initializer_list<juce::Component*>{ &linkBox, &splitButton })
        c->setVisible (input);
    newSongButton.setVisible (!input);
    closeInputButton.setVisible (input && song != nullptr);
    linkBox.setEnabled (!busy);
    splitButton.setEnabled (!busy);
    chooseButton.setEnabled (!busy);
    hqToggle.setVisible (input && proc.hqAvailable());
    hqToggle.setEnabled (!busy);
    hqToggle.setToggleState (proc.getHQ(), juce::dontSendNotification);
    midiToggle.setVisible (input && proc.midiAvailable());
    midiToggle.setEnabled (!busy);
    midiToggle.setToggleState (proc.getMidi(), juce::dontSendNotification);
    refreshPasteButton(); // Paste and Choose file
    const bool showLog = busy || (song == nullptr && !proc.jobLog().isEmpty());
    cancelButton.setVisible (busy);
    copyLogButton.setVisible (showLog);
    saveAllButton.setVisible (song != nullptr && !chordsShown);
    revealButton.setVisible (song != nullptr && !chordsShown);
    stemsTab.setVisible (song != nullptr);
    chordsTab.setVisible (song != nullptr);
    stemsTab.setToggleState (!chordsShown, juce::dontSendNotification);
    chordsTab.setToggleState (chordsShown, juce::dontSendNotification);
    for (auto* b : { &transposeDown, &transposeUp })
        b->setVisible (song != nullptr);
    copyButton.setVisible (song != nullptr && chordsShown);
    const int t = proc.getTranspose();
    saveAllButton.setButtonText (t == 0 ? juce::String()
                                        : juce::String (t > 0 ? "+" : "") +
                                              juce::String (t)); // icon only, plus the shift when transposed
    saveAllButton.setTooltip (t == 0 ? "Save all the stems to a folder as WAVs"
                                     : "Save all the stems pitch-shifted to the transposed key (drums unshifted)");
    chordView.setVisible (song != nullptr && chordsShown);
    chordView.setTranspose (proc.getTranspose());
    resized(); // the top bar and the stems header depend on what's visible
    if (storagePanel != nullptr)
        storagePanel->stateChanged(); // re-reads the disk only when a split starts or ends, or the song changes
    for (auto* row : rows)
        row->setVisible (song != nullptr && !chordsShown);
    songTitle.setVisible (song != nullptr && !input);
    playerBar.setVisible (song != nullptr);
    playerBar.setSong (song);

    // What paint() draws beside the gauge, for screen readers.
    if (song != nullptr)
    {
        const auto& a = song->analysis;
        tempoText.setTitle (a.tempo.bpm > 0 ? "Tempo: " + text::bpm (a.tempo.bpm) + " BPM"
                                            : juce::String ("Tempo: not found"));
        auto loudTitle = "Loudness: " + juce::String (a.loudness.integratedLufs, 1) + " LUFS, sample peak " +
                         juce::String (a.loudness.samplePeakDb, 1) + " dBFS";
        if (a.loudness.truePeakDb)
            loudTitle += ", true peak " + juce::String (*a.loudness.truePeakDb, 1) + " dBTP";
        if (a.loudness.loudnessRangeLu)
            loudTitle += ", loudness range " + juce::String (*a.loudness.loudnessRangeLu, 1) + " LU";
        loudText.setTitle (loudTitle);
    }
    else
    {
        tempoText.setTitle ("Tempo: no song");
        loudText.setTitle ("Loudness: no song");
    }

    if (song != nullptr && song != shownSong)
    {
        shownSong = song;
        songTitle.setSong (song);
        chordView.setSong (song);
    }
    // While transposed, a drag hands the DAW the pitch-shifted files, made in the background (see
    // TransposedFiles); the drums stay unshifted, so they're dragged from the song's own file.
    auto& shifted = proc.transposedFiles();
    shifted.request (song, t);
    if (song != nullptr)
    {
        const bool ready = t == 0 || shifted.isReady();
        const auto pick = [&] (const juce::File& original, const juce::File& transposedFile)
        { return t == 0 ? original : transposedFile; };
        for (int i = 0; i < numStems; ++i)
        {
            const auto stem = stemOrder[(size_t) i];
            const bool drums = stem == Stem::Drums;
            rows[i]->setFile (drums ? song->stemFile (stem) : pick (song->stemFile (stem), shifted.stemFile (stem)));
        }
        rows[numStems]->setFile (pick (song->fullMixFile(), shifted.fullMixFile()));
        rows[numStems + 1]->setFile (pick (song->instrumentalFile(), shifted.instrumentalFile()));

        // MIDI handles while MIDI is on, or when the song has MIDI from before; none otherwise.
        const bool songHasMidi = std::any_of (midiStems.begin(), midiStems.end(), [&] (const MidiStem& m)
                                              { return song->midiFile (m.stem).existsAsFile(); });
        for (const auto& m : midiStems)
        {
            const auto i = (int) (std::find (stemOrder.begin(), stemOrder.end(), m.stem) - stemOrder.begin());
            // While the transposed files are being made there's no MIDI to drag yet (a missing one is
            // crossed out, as for a stem without notes).
            const auto file = t == 0 ? song->midiFile (m.stem)
                                     : song->midiFile (m.stem).existsAsFile() ? shifted.midiFile (m.stem) : juce::File();
            rows[i]->setMidiFile (file, proc.getMidi() || songHasMidi);
        }
        for (int i = 0; i < rows.size(); ++i)
        {
            const bool drums = i < numStems && stemOrder[(size_t) i] == Stem::Drums;
            rows[i]->setTransposed (drums ? 0 : t, ready);
            rows[i]->refresh();
        }
    }
    updateGauge();
    updatePlayerBar();
    repaint();
}

void justStemEditor::updateGauge()
{
    Gauge::State s;
    if (proc.isBusy())
    {
        const auto st = proc.jobStatus();
        s.caption = st.step.upToFirstOccurrenceOf (" (", false, false);
        if (s.caption.isEmpty()) s.caption = "Starting";
        s.fraction = st.fraction;
        if (st.secondsLeft >= 0) // compiling the model: a countdown, as it's a one-off wait of minutes
        {
            const int left = juce::roundToInt (st.secondsLeft);
            s.value = left > 0 ? text::minutesSeconds (left) : juce::String ("Almost");
            s.unit = left > 0 ? "one-time setup" : "done, one-time setup";
        }
        else
        {
            s.value = st.fraction >= 0 ? juce::String (juce::roundToInt (st.fraction * 100))
                                       : juce::String::fromUTF8 ("\xe2\x80\xa6");
            s.unit = st.fraction >= 0 ? "%" : "";
        }
    }
    else if (auto song = proc.getSong())
    {
        // The key follows Transpose. "C# minor" -> value "C#", unit "minor · 12A"; the arc is the Camelot number.
        const auto& detected = song->analysis.key;
        const auto key = detected.transposed (proc.getTranspose());
        const auto name = juce::String (key.name());
        const auto camelot = juce::String (key.camelot());
        const bool sure = detected.votes >= 2 && detected.confidence > 0.5f;
        s.caption = "Key";
        s.value = name.upToFirstOccurrenceOf (" ", false, false);
        s.unit = name.fromFirstOccurrenceOf (" ", false, false) + juce::String::fromUTF8 (" \xc2\xb7 ") + camelot +
                 (sure ? "" : " ?");
        s.slots = 12; // a place on the Camelot wheel, not an amount
        s.activeSlot = camelot.getIntValue() - 1;
    }
    else
    {
        s.caption = "Key";
    }
    gauge.set (s);
}

void justStemEditor::updatePlayerBar()
{
    playerBar.update();
    // Following the DAW, clicking a bar can't seek (see onSeek), so no pointing hand.
    chordView.setMouseCursor (proc.player().followsHost() ? juce::MouseCursor::NormalCursor
                                                          : juce::MouseCursor::PointingHandCursor);
}

void justStemEditor::timerCallback()
{
    if (!updateButton.isVisible())
        if (const auto v = proc.updates().newerVersion(); v.isNotEmpty())
        {
            updateButton.setButtonText ("Update to " + v);
            updateButton.setTooltip ("justStem " + v + " is out: open the download page");
            updateButton.setVisible (true);
            resized();
            if (!UpdateCheck::wasDismissed (v)) showUpdatePopup (v);
        }
    if (proc.isBusy())
    {
        updateGauge();
        // The log only ever grows: repaint it when a line was added.
        if (const int lines = proc.jobLog().size(); lines != shownLogLines)
        {
            if (lines < shownLogLines)
            {
                logScroll = 0;
                logWheelPx = 0.0f;
            }
            shownLogLines = lines;
            repaint (stemsArea);
        }
    }
    else
    {
        updatePlayerBar();
        if (chordView.isVisible()) chordView.setPosition (proc.player().positionSeconds());
    }
}

// ============================================================================ actions
void justStemEditor::startFromInput()
{
    const auto text = linkBox.getText().trim();
    if (text.isEmpty()) return chooseFile();
    if (isYouTubeLink (text)) return proc.startYouTube (text);
    if (juce::File::isAbsolutePath (text) && juce::File (text).existsAsFile())
        return proc.startFile (juce::File (text));
    proc.showError ("That doesn't look like a YouTube link or an audio file.");
}

void justStemEditor::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> (
        "Choose a song", juce::File::getSpecialLocation (juce::File::userMusicDirectory), supportedAudioWildcards());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<justStemEditor> (this)] (const juce::FileChooser& fc)
                          {
                              if (safe != nullptr && fc.getResult().existsAsFile()) safe->proc.startFile (fc.getResult());
                          });
}

void justStemEditor::saveAll()
{
    if (proc.getSong() == nullptr || proc.isExporting()) return;
    chooser = std::make_unique<juce::FileChooser> ("Save all stems to...",
                                                   juce::File::getSpecialLocation (juce::File::userDesktopDirectory));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<justStemEditor> (this)] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr) return;
                              if (const auto dest = fc.getResult(); dest.isDirectory())
                                  safe->proc.exportStems (dest, safe.getComponent());
                          });
}

bool justStemEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    // Not justStem's own stems: one dragged out to a DAW track and let go over this window by
    // mistake would start splitting it.
    return !proc.isBusy() && files.size() == 1 && !juce::File (files[0]).isAChildOf (juststem::paths::stems());
}

void justStemEditor::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false;
    repaint();
    if (isInterestedInFileDrag (files)) proc.startFile (juce::File (files[0]));
}

void justStemEditor::refreshPasteButton()
{
    // Both sit inside the link box, so they go once a link is typed (and never cover it).
    const bool show = inputShown() && !proc.isBusy() && linkBox.isEmpty();
    pasteButton.setVisible (show);
    chooseButton.setVisible (show);
}

// ============================================================================ new song
bool justStemEditor::inputShown() const { return proc.isBusy() || proc.getSong() == nullptr || wantInput; }

void justStemEditor::showInput (bool show)
{
    wantInput = show;
    if (!show) proc.showError ({}); // drop a stale "not a link" message with the box
    refreshAll();
    if (show) linkBox.grabKeyboardFocus();
}

// ============================================================================ storage
void justStemEditor::showStorage()
{
    storagePanel = std::make_unique<StoragePanel> (
        [this]
        {
            auto s = proc.getSong();
            return s != nullptr ? s->folder : juce::File();
        },
        [this] { return proc.isBusy(); }, &justStemProcessor::songsInUse, &justStemProcessor::anyBusy);
    storagePanel->about = juce::String ("justStem ") + JUSTSTEM_VERSION;
    if (proc.wrapperType != juce::AudioProcessor::wrapperType_Undefined) // tools/uitest: no format
        storagePanel->about << juce::String::fromUTF8 ("  \xc2\xb7  ")
                            << juce::AudioProcessor::getWrapperTypeDescription (proc.wrapperType);
    storagePanel->onClose = [this]
    {
        juce::MessageManager::callAsync (
            [safe = juce::Component::SafePointer<justStemEditor> (this)]
            {
                if (safe != nullptr) safe->storagePanel.reset();
            });
    };
    storagePanel->onOpen = [this] (const juce::File& folder)
    {
        proc.openSaved (folder);
        storagePanel->onClose();
    };
    addAndMakeVisible (*storagePanel);
    storagePanel->setBounds (getLocalBounds());
    storagePanel->grabKeyboardFocus();
}

bool justStemEditor::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (updatePopup != nullptr && updatePopup->onLater)
        {
            updatePopup->onLater();
            return true;
        }
        if (storagePanel != nullptr && storagePanel->onClose)
        {
            storagePanel->onClose();
            return true;
        }
    }
    if (key == juce::KeyPress::spaceKey && updatePopup == nullptr && storagePanel == nullptr &&
        visibleSong() != nullptr && !proc.player().followsHost() && !linkBox.hasKeyboardFocus (true))
    {
        proc.player().setPlaying (!proc.player().isPlaying());
        updatePlayerBar();
        return true;
    }
    return false;
}

void justStemEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const auto log = proc.jobLog();
    const bool showLog = proc.isBusy() || (visibleSong() == nullptr && !log.isEmpty());
    if (!showLog || !stemsArea.contains (e.getEventRelativeTo (this).getPosition())) return;
    if (std::abs (wheel.deltaY) <= std::abs (wheel.deltaX) || wheel.deltaY == 0.0f) return;
    constexpr int lineH = 19;
    const int fit = std::max (1, stemsArea.reduced (0, 8).getHeight() / lineH);
    const int maxScroll = std::max (0, log.size() - fit);
    int steps = 0;
    if (wheel.isSmooth)
    {
        logWheelPx += wheel.deltaY * 256.0f;
        steps = (int) (logWheelPx / (float) lineH);
        logWheelPx -= (float) (steps * lineH);
    }
    else
    {
        steps = wheel.deltaY > 0.0f ? 3 : -3;
    }
    const int next = std::clamp (logScroll + steps, 0, maxScroll);
    if (next != logScroll)
    {
        logScroll = next;
        repaint (stemsArea);
    }
}

// ============================================================================ chords
void justStemEditor::showChords (bool show)
{
    chordsShown = show;
    refreshAll();
}

void justStemEditor::copyChords()
{
    auto song = proc.getSong();
    if (song == nullptr) return;
    juce::SystemClipboard::copyTextToClipboard (ChordView::chartText (*song, proc.getTranspose()));
    copyButton.setButtonText ("Copied");
    resized();
    juce::Timer::callAfterDelay (1500,
                                 [safe = juce::Component::SafePointer<justStemEditor> (this)]
                                 {
                                     if (safe != nullptr)
                                     {
                                         safe->copyButton.setButtonText ({});
                                         safe->resized();
                                     }
                                 });
}

void justStemEditor::copyLog()
{
    const auto log = proc.jobLog();
    if (log.isEmpty()) return;
    juce::SystemClipboard::copyTextToClipboard (log.joinIntoString ("\n"));
    copyLogButton.setButtonText ("Copied");
    resized();
    juce::Timer::callAfterDelay (1500,
                                 [safe = juce::Component::SafePointer<justStemEditor> (this)]
                                 {
                                     if (safe != nullptr)
                                     {
                                         safe->copyLogButton.setButtonText ({});
                                         safe->resized();
                                     }
                                 });
}

void justStemEditor::showUpdatePopup (const juce::String& version)
{
    updatePopup = std::make_unique<UpdatePopup> (version);
    const auto close = [this, version]
    {
        UpdateCheck::dismiss (version);
        juce::MessageManager::callAsync (
            [safe = juce::Component::SafePointer<justStemEditor> (this)]
            {
                if (safe != nullptr) safe->updatePopup.reset();
            });
    };
    updatePopup->onLater = close;
    updatePopup->onDownload = [close]
    {
        UpdateCheck::releasePage().launchInDefaultBrowser();
        close();
    };
    addAndMakeVisible (*updatePopup);
    updatePopup->setBounds (getLocalBounds());
    updatePopup->grabKeyboardFocus();
}
