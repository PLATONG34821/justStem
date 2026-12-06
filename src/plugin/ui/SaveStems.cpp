#include "SaveStems.h"
#include "../../io/AppPaths.h"

#include <filesystem>
#include <new>
#include <utility>

namespace juststem::ui
{
namespace
{
/** Saves the stems, the instrumental, the full mix and the MIDI into a folder (copies, or pitch-shifted when transposed) on a
    background thread, with a progress window and Cancel. Owned by the processor via StemExport. */
class SaveStems final : public StemExport, private juce::ThreadWithProgressWindow
{
public:
    SaveStems (SongResultPtr s, int semis, juce::File folder, bool ownsDir, juce::Component* centreAround,
               std::function<void()> finished)
        : juce::ThreadWithProgressWindow (semis == 0 ? juce::String ("Saving stems")
                                                     : "Saving stems transposed " +
                                                           juce::String (semis > 0 ? "+" : "") + juce::String (semis),
                                          true, true, -1, {}, centreAround),
          song (std::move (s)), semitones (semis), dir (std::move (folder)), createdDir (ownsDir),
          onFinished (std::move (finished))
    {
        setStatusMessage (semis == 0 ? "Copying 6 stems, the instrumental, the full mix and the MIDI..."
                                     : "Pitch-shifting 5 stems (keeping drums), the instrumental, the full mix and the MIDI...");
    }

    ~SaveStems() override
    {
        signalThreadShouldExit();
        stopThread (-1); // WAV writes check cancellation every 64K frames; never force-kill the thread
        if (!done && createdDir) dir.deleteRecursively();
    }

    void cancel() override { signalThreadShouldExit(); }

    void launch() { launchThread(); }

    void run() override
    {
        if (!createdDir)
        {
            error = "Couldn't create destination folder.";
            return;
        }
        try
        {
            const auto progress = [this] (double f)
            {
                setProgress (f);
                return !threadShouldExit();
            };
            done = semitones == 0 ? copyStems (*song, dir, progress)
                                  : saveTransposedStems (*song, semitones, dir, progress);
        }
        catch (const std::bad_alloc&)
        {
            error = "Not enough memory to save the stems.";
        }
        catch (const std::exception& e)
        {
            error = juce::String::fromUTF8 (e.what());
        }
    }

    void threadComplete (bool userPressedCancel) override
    {
        if (done)
        {
            if (paths::dataOverride() == juce::File()) dir.revealToUser();
        }
        else
        {
            if (createdDir) dir.deleteRecursively(); // cancelled or failed: only remove folders we created
            if (error.isNotEmpty() && !userPressedCancel)
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                        "Couldn't save the stems", error);
        }
        if (auto cb = std::move (onFinished)) juce::MessageManager::callAsync (std::move (cb));
    }

private:
    SongResultPtr song;
    int semitones;
    juce::File dir;
    bool createdDir = false;
    std::function<void()> onFinished;
    bool done = false;
    juce::String error;
};
} // namespace

std::unique_ptr<StemExport> startSaveStems (SongResultPtr song, int semitones, const juce::File& dest,
                                            juce::Component* centreAround, std::function<void()> onFinished)
{
    // A new folder each time ("... stems (2)"), created atomically so an earlier export is never overwritten.
    juce::String suffix = " stems";
    if (semitones != 0)
        suffix << " (" << (semitones > 0 ? "+" : "") << semitones << ", "
               << juce::String (song->analysis.key.transposed (semitones).name()) << ")";
    auto title = paths::folderNameFor (song->title);
    // Leave margin for suffix and collision counter inside 255-byte filesystem component limits.
    constexpr size_t maxBaseBytes = 180;
    if (title.toUTF8().sizeInBytes() > maxBaseBytes)
    {
        while (title.length() > 1 && title.toUTF8().sizeInBytes() > maxBaseBytes)
            title = title.dropLastCharacters (1);
    }
    const auto baseName = paths::folderNameFor (title + suffix);

    juce::File dir = dest.getChildFile (baseName);
    bool createdDir = false;
    std::error_code ec;
    const auto tryClaim = [&] (const juce::String& candidateName)
    {
        const auto candidate = dest.getChildFile (candidateName);
        const std::string utf8 = candidate.getFullPathName().toStdString();
        const std::filesystem::path path (std::u8string (utf8.begin(), utf8.end()));
        if (std::filesystem::create_directory (path, ec) && !ec)
        {
            dir = candidate;
            createdDir = true;
            return true;
        }
        return false;
    };

    if (!tryClaim (baseName))
    {
        for (int n = 2; n <= 1000 && !createdDir; ++n)
            if (tryClaim (baseName + " (" + juce::String (n) + ")")) break;
        if (!createdDir)
            tryClaim (baseName + " (" + juce::Uuid().toString().substring (0, 8) + ")");
    }

    auto exp = std::make_unique<SaveStems> (std::move (song), semitones, dir, createdDir, centreAround,
                                            std::move (onFinished));
    exp->launch();
    return exp;
}
} // namespace juststem::ui
