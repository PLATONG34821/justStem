#pragma once

#include "PluginProcessor.h"
#include "ui/ChordView.h"
#include "ui/Gauge.h"
#include "ui/PlayerBar.h"
#include "ui/SongTitle.h"
#include "ui/StoragePanel.h"
#include "ui/Theme.h"
#include "ui/UpdatePopup.h"
#include "ui/Widgets.h"

#include <juce_audio_processors/juce_audio_processors.h>

/** The plug-in window, top to bottom:
      top bar     YouTube link | "justStem" | Choose file, Split, Storage; with a song open: its title | "justStem" | New song, Storage
      readouts    TEMPO (left), the key gauge (centre; shows progress while splitting), LOUDNESS (right)
      stems       tabs: one row per stem (mute, solo, volume, drag-to-DAW), or the chords
      player bar  play, seek, time, Follow DAW (only with a song open) */
class justStemEditor final : public juce::AudioProcessorEditor,
                             public juce::DragAndDropContainer,
                             public juce::FileDragAndDropTarget,
                             private juce::ChangeListener,
                             private juce::Timer
{
public:
    explicit justStemEditor (justStemProcessor&);
    ~justStemEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override
    {
        dropHover = true;
        repaint();
    }
    void fileDragExit (const juce::StringArray&) override
    {
        dropHover = false;
        repaint();
    }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refreshAll(); }
    void timerCallback() override;
    void refreshAll();
    void updateGauge();
    void updatePlayerBar();
    void startFromInput();
    void chooseFile();
    void saveAll();
    void showStorage();
    void showChords (bool);
    /** Copies the text; `button` (an icon-only pill) says "Copied" for a moment. */
    void copyToClipboard (const juce::String& text, juststem::ui::PillButton& button);
    /** The lower area shows the job's log while working (and after an error), instead of the stems. */
    bool logShown() const;
    static constexpr int logLineH = 19;
    juce::Rectangle<int> logArea() const { return stemsArea.reduced (0, 8); }
    int maxLogScroll (int lines) const;
    /** The link box (and Choose file / Split) are shown with no song open, while working, or after New song. */
    bool inputShown() const;
    void showInput (bool);
    void refreshPasteButton();
    /** The song on screen: the open one, or none while a new one is being split. */
    juststem::SongResultPtr visibleSong() const { return proc.isBusy() ? nullptr : proc.getSong(); }

    justStemProcessor& proc;
    juststem::ui::StemLookAndFeel lnf;

    // layout regions (set in resized)
    juce::Rectangle<int> wordmarkArea, tabsArea, tempoArea, loudArea, stemsHeader, stemsArea, transposeArea;
    juce::Rectangle<int> mixesBox; // behind the Full mix and Instrumental rows

    juce::TextEditor linkBox;
    juststem::ui::PillButton chooseButton{ {}, juststem::ui::icons::fileImport() };
    juststem::ui::PillButton splitButton{ {}, juststem::ui::icons::split() };
    juststem::ui::PillButton cancelButton{ {}, juststem::ui::icons::close() };
    juststem::ui::PillButton pasteButton{ {},
                                          juststem::ui::icons::paste() }; // DAWs often keep Cmd/Ctrl+V for themselves
    juststem::ui::PillButton newSongButton{ {}, juststem::ui::icons::plus() };
    juststem::ui::PillButton closeInputButton{ {}, juststem::ui::icons::close() };
    juststem::ui::PillButton hqToggle{ "HQ" };     // on/off; downloads BS-RoFormer on first use when not bundled
    juststem::ui::PillButton midiToggle{ "MIDI" }; // on/off; downloads Transkun on first use
    juststem::ui::PillButton copyLogButton{ {}, juststem::ui::icons::copy() };
    bool wantInput = false; // New song pressed while a song is open
    std::unique_ptr<juce::FileChooser> chooser;

    juststem::ui::Gauge gauge;
    juststem::ui::ReadoutText tempoText, loudText; // the painted tempo and loudness, for screen readers
    juce::OwnedArray<juststem::ui::StemRow> rows;
    juststem::ui::PillButton revealButton{ {}, juststem::ui::icons::folder() };
    juststem::ui::PillButton saveAllButton{ {}, juststem::ui::icons::download() };
    juststem::ui::PillButton storageButton{ {}, juststem::ui::icons::drive() };
    juststem::ui::PillButton updateButton{ "Update",
                                           juststem::ui::icons::download() }; // only when a newer release is out
    std::unique_ptr<juststem::ui::StoragePanel> storagePanel;
    std::unique_ptr<juststem::ui::UpdatePopup> updatePopup; // once per new version, until Later / Download
    void showUpdatePopup (const juce::String& version);

    juststem::ui::TabButton stemsTab{ "Stems" }, chordsTab{ "Chords" };
    juststem::ui::ChordView chordView;
    juststem::ui::PillButton transposeDown{ {}, juststem::ui::icons::minus() },
        transposeUp{ {}, juststem::ui::icons::plus() };
    juststem::ui::PillButton copyButton{ {}, juststem::ui::icons::copy() };
    bool chordsShown = false;

    juststem::ui::SongTitle songTitle;
    juststem::ui::PlayerBar playerBar{ proc.player(),
                                       proc.wrapperType != juce::AudioProcessor::wrapperType_Standalone };

    juststem::SongResultPtr shownSong;
    int shownLogLines = -1; // log lines on screen while working
    int logScroll = 0;      // lines scrolled up from the newest log line
    float logWheelPx = 0.0f;
    bool dropHover = false;

    // Shows the buttons' tooltips. A child of the editor (not a desktop window), so it stays inside the
    // plug-in window in every host. Declared last so it's created after, and destroyed before, the rest.
    juce::TooltipWindow tooltips{ this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (justStemEditor)
};
