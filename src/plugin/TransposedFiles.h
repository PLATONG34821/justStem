#pragma once

#include "SongResult.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace juststem
{
/** The song's pitch-shifted files for drag and drop: while a song is transposed, the pitched stems, the
    instrumental, the full mix and the MIDI are written (as WAV and MIDI) in the background into
    "<song folder>/transposed (+3)", so a drag has real files to hand to the DAW. Drums stay unshifted
    and are dragged from the song's own file. Only the latest key is kept; going back to 0 removes it.
    Message thread, except the worker. */
class TransposedFiles
{
public:
    /** `changed` runs on the message thread when the files become ready, or stop being. */
    explicit TransposedFiles (std::function<void()> changed);
    ~TransposedFiles();

    /** The song and key to have files for (semitones 0, or no song: none, and any left over are removed).
        Starts rendering after a short pause, so stepping through keys renders only where it stops. */
    void request (SongResultPtr song, int semitones);

    /** True while the files for the requested song and key are being made (or about to be). */
    bool isPreparing() const { return preparing; }
    /** Whether the files for the requested song and key are written. */
    bool isReady() const { return readyDir != juce::File(); }

    /** The files, or an empty File while they aren't ready. The stem must be a pitched one. */
    juce::File stemFile (Stem) const;
    juce::File instrumentalFile() const;
    juce::File fullMixFile() const;
    juce::File midiFile (Stem) const;

private:
    struct Job
    {
        std::thread thread;
        std::atomic<bool> cancel{ false }, finished{ false };
    };
    struct Shared
    {
        std::mutex mutex;
        TransposedFiles* owner = nullptr; // null once the owner is gone
    };

    void cancelAll();
    void reap (bool all);
    void finish (std::uint64_t id, const juce::File& dir, const juce::File& songFolder, bool ok);
    static juce::File dirFor (const SongResult&, int semitones);
    static void removeAll (const juce::File& songFolder, const juce::File& except = {});

    std::function<void()> changed;
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    std::vector<std::unique_ptr<Job>> jobs;
    std::uint64_t currentId = 0; // the request being waited for (message thread)
    bool preparing = false;
    juce::File readyDir, requestedFolder;
    int requestedSemitones = 0;
};
} // namespace juststem
