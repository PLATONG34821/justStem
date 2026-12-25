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
/** The song's pitch-shifted files for drag and drop: while a song is transposed, the stems (the drums
    unshifted, at the others' level), the instrumental, the full mix and the MIDI are made in the
    background (saveTransposedStems), so a drag has real files to hand to the DAW.

    They wait in a cache, "<song folder>/.transposed (+3)", which is deleted once no justStem has that
    song at that key. A DAW may go on playing the very file it was given, though, so a file that is
    dragged moves to "<song folder>/transposed (+3)" first (see keep), where it stays as long as the song.
    Message thread, except the worker and the destructor. */
class TransposedFiles
{
public:
    /** `changed` runs on the message thread when the files are made, couldn't be, or have moved. */
    explicit TransposedFiles (std::function<void()> changed);
    ~TransposedFiles();

    /** The song and key to have files for (semitones 0, or no song: none). Starts making the missing ones
        after a short pause, so stepping through keys only makes those for the last. */
    void request (SongResultPtr song, int semitones);

    /** True while the requested files are being made (or about to be). */
    bool isPreparing() const { return preparing; }
    /** Whether all the requested files are there. */
    bool isReady() const;
    /** Why they couldn't be made (e.g. the disk is full), or empty. The next key asked for tries again. */
    const juce::String& error() const { return problem; }

    /** The files, or an empty File while they aren't there (or when the stem has no MIDI). */
    juce::File stemFile (Stem) const;
    juce::File instrumentalFile() const;
    juce::File fullMixFile() const;
    juce::File midiFile (Stem) const;

    /** To call with a file that is being dragged out: the file to give the DAW, which is never deleted
        from under it. An empty File if it's gone (it's made again). Any other file comes back as it is. */
    juce::File keep (const juce::File&);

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

    void startJob (SongResultPtr, int semitones);
    void cancelJobs();
    void joinJobs (bool all);
    /** Gives up the cache of the song and key asked for last. */
    void releaseCache();
    void finished (std::uint64_t id, const juce::String& error);
    juce::File find (const juce::String& name) const;

    std::function<void()> changed;
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    std::vector<std::unique_ptr<Job>> jobs;
    std::uint64_t currentId = 0; // the job whose files are waited for
    bool preparing = false;
    juce::String problem;
    // What was asked for last: the song's folder, its kept files and its cache at that key (none at key 0).
    juce::File songFolder, kept, cache;
};
} // namespace juststem
