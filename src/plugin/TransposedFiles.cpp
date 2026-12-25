#include "TransposedFiles.h"

#include "../core/Transcriber.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <chrono>
#include <new>
#include <stdexcept>

namespace juststem
{
namespace
{
constexpr auto cachePrefix = ".transposed (", tmpMark = ".tmp-";

juce::String wav (const juce::String& name) { return name + ".wav"; }
juce::String wav (Stem s) { return juce::String (stemWavName (s)); }
juce::String mid (Stem s) { return juce::String (stemMidiName (s)); }

/** The caches that some justStem in this process uses (each once per justStem), so that none deletes
    another's. Also held while a finished cache is put in place, or an unused one deleted. */
std::mutex cachesLock;
std::vector<juce::File>& cachesInUse()
{
    static std::vector<juce::File> caches;
    return caches;
}

bool isInUse (const juce::File& cache)
{
    const auto& caches = cachesInUse();
    return std::find (caches.begin(), caches.end(), cache) != caches.end();
}

/** Deletes what is left of earlier keys (after a crash, or from another process). */
void removeUnusedCaches (const juce::File& songFolder)
{
    const auto anHourAgo = juce::Time::getCurrentTime() - juce::RelativeTime::hours (1);
    for (const auto& dir : songFolder.findChildFiles (juce::File::findDirectories, false,
                                                      juce::String (cachePrefix) + "*", juce::File::FollowSymlinks::no))
    {
        // One that is still being made cleans up after itself.
        const bool beingMade = dir.getFileName().contains (tmpMark) && dir.getLastModificationTime() > anHourAgo;
        if (!beingMade && !isInUse (dir) && !dir.isSymbolicLink()) dir.deleteRecursively();
    }
}

/** Every file of the transposed song is in `kept` or in `cache`: the MIDI of just the stems that have it. */
bool hasEveryFile (const juce::File& kept, const juce::File& cache)
{
    const auto has = [&] (const juce::String& name)
    { return kept.getChildFile (name).existsAsFile() || cache.getChildFile (name).existsAsFile(); };
    const auto song = cache.getParentDirectory();
    return has (wav (instrumentalName)) && has (wav (fullMixName)) &&
           std::all_of (stemOrder.begin(), stemOrder.end(), [&] (Stem s) { return has (wav (s)); }) &&
           std::all_of (midiStems.begin(), midiStems.end(), [&] (const MidiStem& m)
                        { return has (mid (m.stem)) || !song.getChildFile (mid (m.stem)).existsAsFile(); });
}
} // namespace

TransposedFiles::TransposedFiles (std::function<void()> onChanged) : changed (std::move (onChanged))
{
    shared->owner = this;
}

TransposedFiles::~TransposedFiles()
{
    {
        const std::lock_guard<std::mutex> lock (shared->mutex);
        shared->owner = nullptr;
    }
    cancelJobs();
    joinJobs (true);
    releaseCache();
}

void TransposedFiles::request (SongResultPtr song, int semitones)
{
    const auto folder = song != nullptr ? song->folder : juce::File();
    const bool wanted = folder != juce::File() && semitones != 0;
    const auto keyFolder = "transposed (" + text::withSign (semitones) + ")";
    const auto newKept = wanted ? folder.getChildFile (keyFolder) : juce::File();
    if (folder == songFolder && newKept == kept && (!wanted || preparing || problem.isNotEmpty() || isReady())) return;

    cancelJobs();
    joinJobs (false);
    releaseCache();
    ++currentId;
    preparing = false;
    problem.clear();
    songFolder = folder;
    kept = newKept;
    cache = wanted ? folder.getChildFile ("." + keyFolder) : juce::File();
    if (folder != juce::File())
    {
        const std::lock_guard<std::mutex> lock (cachesLock);
        if (wanted) cachesInUse().push_back (cache);
        removeUnusedCaches (folder);
    }
    if (wanted && !isReady()) startJob (std::move (song), semitones);
}

void TransposedFiles::startJob (SongResultPtr song, int semitones)
{
    preparing = true;
    auto job = std::make_unique<Job>();
    job->thread = std::thread (
        [&cancel = job->cancel, &done = job->finished, sh = shared, id = currentId, source = std::move (song),
         semitones, keptDir = kept, cacheDir = cache]
        {
            // Pause first: stepping through keys only makes the files for the one it stops on.
            for (int i = 0; i < 10 && !cancel; ++i)
                std::this_thread::sleep_for (std::chrono::milliseconds (50));
            juce::String error;
            if (!cancel)
            {
                const auto tmp = cacheDir.getSiblingFile (cacheDir.getFileName() + tmpMark + juce::Uuid().toString());
                const juce::ScopeGuard cleanUp{ [&tmp] { tmp.deleteRecursively(); } };
                try
                {
                    // Creating a folder also creates the ones it's in: a song deleted meanwhile mustn't come back.
                    if (!source->folder.isDirectory()) throw std::runtime_error ("The song's folder is gone");
                    if (saveTransposedStems (*source, semitones, tmp, [&cancel] (double) { return !cancel.load(); }))
                    {
                        const std::lock_guard<std::mutex> lock (cachesLock);
                        // Another justStem may have made the same ones meanwhile.
                        if (!cancel && !hasEveryFile (keptDir, cacheDir) &&
                            !(cacheDir.deleteRecursively() && tmp.moveFileTo (cacheDir)))
                            throw std::runtime_error ("Can't write " + cacheDir.getFullPathName().toStdString());
                    }
                }
                catch (const std::bad_alloc&)
                {
                    error = "Not enough memory";
                }
                catch (const std::exception& e)
                {
                    error = juce::String::fromUTF8 (e.what());
                }
            }
            done = true;
            juce::MessageManager::callAsync (
                [sh, id, error]
                {
                    const std::lock_guard<std::mutex> lock (sh->mutex);
                    if (sh->owner != nullptr) sh->owner->finished (id, error);
                });
        });
    jobs.push_back (std::move (job));
}

void TransposedFiles::finished (std::uint64_t id, const juce::String& error)
{
    if (id != currentId) return; // another song or key was asked for since
    preparing = false;
    problem = error;
    if (changed) changed();
}

void TransposedFiles::cancelJobs()
{
    for (auto& job : jobs)
        job->cancel = true;
}

void TransposedFiles::joinJobs (bool all)
{
    std::erase_if (jobs,
                   [all] (const auto& job)
                   {
                       if (!all && !job->finished) return false;
                       job->thread.join();
                       return true;
                   });
}

void TransposedFiles::releaseCache()
{
    if (cache == juce::File()) return;
    const std::lock_guard<std::mutex> lock (cachesLock);
    auto& caches = cachesInUse();
    if (const auto it = std::find (caches.begin(), caches.end(), cache); it != caches.end()) caches.erase (it);
    if (!isInUse (cache)) cache.deleteRecursively();
}

// ============================================================================ the files
juce::File TransposedFiles::find (const juce::String& name) const
{
    for (const auto& dir : { kept, cache })
        if (dir != juce::File() && dir.getChildFile (name).existsAsFile()) return dir.getChildFile (name);
    return {};
}

bool TransposedFiles::isReady() const { return kept != juce::File() && !preparing && hasEveryFile (kept, cache); }
juce::File TransposedFiles::stemFile (Stem s) const { return find (wav (s)); }
juce::File TransposedFiles::instrumentalFile() const { return find (wav (instrumentalName)); }
juce::File TransposedFiles::fullMixFile() const { return find (wav (fullMixName)); }
juce::File TransposedFiles::midiFile (Stem s) const { return find (mid (s)); }

juce::File TransposedFiles::keep (const juce::File& file)
{
    if (cache == juce::File() || file.getParentDirectory() != cache) return file;
    const auto forGood = kept.getChildFile (file.getFileName());
    if (!forGood.existsAsFile()) // it is when it was dragged before, or from another justStem
    {
        kept.createDirectory();
        file.moveFileTo (forGood);
    }
    if (changed) changed(); // it's in another place now, or it's gone and made again
    return forGood.existsAsFile() ? forGood : juce::File();
}
} // namespace juststem
