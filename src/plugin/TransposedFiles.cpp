#include "TransposedFiles.h"

#include <juce_events/juce_events.h>

#include <chrono>

namespace juststem
{
namespace
{
constexpr auto prefix = "transposed (";

juce::String keyName (int semitones) { return juce::String (semitones > 0 ? "+" : "") + juce::String (semitones); }

bool complete (const juce::File& dir)
{
    return dir.getChildFile ("instrumental.wav").existsAsFile() && dir.getChildFile ("full mix.wav").existsAsFile();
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
    cancelAll();
    reap (true);
}

juce::File TransposedFiles::dirFor (const SongResult& song, int semitones)
{
    return song.folder.getChildFile (juce::String (prefix) + keyName (semitones) + ")");
}

void TransposedFiles::removeAll (const juce::File& songFolder, const juce::File& except)
{
    for (const auto& entry : juce::RangedDirectoryIterator (songFolder, false, juce::String (prefix) + "*",
                                                           juce::File::findDirectories, juce::File::FollowSymlinks::no))
    {
        const auto dir = entry.getFile();
        // The finished folders only ("... (+3)"); a running job's is "... (+3).tmp-<n>" and cleans up itself.
        if (dir != except && dir.getFileName().endsWith (")") && !dir.isSymbolicLink()) dir.deleteRecursively();
    }
}

void TransposedFiles::cancelAll()
{
    for (auto& job : jobs)
        job->cancel = true;
}

void TransposedFiles::reap (bool all)
{
    for (auto it = jobs.begin(); it != jobs.end();)
    {
        if (all || (*it)->finished)
        {
            if ((*it)->thread.joinable()) (*it)->thread.join();
            it = jobs.erase (it);
        }
        else
            ++it;
    }
}

juce::File TransposedFiles::stemFile (Stem s) const
{
    return isReady() ? readyDir.getChildFile (juce::String (stemWavName (s))) : juce::File();
}
juce::File TransposedFiles::instrumentalFile() const
{
    return isReady() ? readyDir.getChildFile ("instrumental.wav") : juce::File();
}
juce::File TransposedFiles::fullMixFile() const
{
    return isReady() ? readyDir.getChildFile ("full mix.wav") : juce::File();
}
juce::File TransposedFiles::midiFile (Stem s) const
{
    return isReady() ? readyDir.getChildFile (juce::String (stemMidiName (s))) : juce::File();
}

void TransposedFiles::finish (std::uint64_t id, const juce::File& dir, const juce::File& songFolder, bool ok)
{
    if (id != currentId) return; // a newer request replaced this one
    preparing = false;
    if (ok)
    {
        readyDir = dir;
        removeAll (songFolder, dir);
    }
    if (changed) changed();
}

void TransposedFiles::request (SongResultPtr song, int semitones)
{
    const auto folder = song != nullptr ? song->folder : juce::File();
    if (folder == requestedFolder && semitones == requestedSemitones && (preparing || isReady())) return;
    const bool wasActive = preparing || isReady();
    const auto previousFolder = requestedFolder;
    requestedFolder = folder;
    requestedSemitones = semitones;
    cancelAll();
    reap (false);
    ++currentId;
    preparing = false;
    readyDir = juce::File();

    if (song == nullptr || folder == juce::File() || semitones == 0)
    {
        // Back at the original key (or another song): nothing is kept for the old one.
        for (const auto& f : { previousFolder, folder })
            if (f != juce::File() && f.isDirectory()) removeAll (f);
        if (wasActive && changed) changed();
        return;
    }

    const auto dir = dirFor (*song, semitones);
    if (complete (dir))
    {
        readyDir = dir;
        removeAll (folder, dir);
        if (changed) changed();
        return;
    }

    preparing = true;
    auto job = std::make_unique<Job>();
    auto* raw = job.get();
    const auto id = currentId;
    auto sh = shared;
    job->thread = std::thread (
        [raw, sh, jobSong = std::move (song), semitones, dir, id]
        {
            const auto tmp = dir.getSiblingFile (dir.getFileName() + ".tmp-" + juce::String ((juce::int64) id));
            bool ok = false;
            // Pause first: stepping through keys only renders the one it stops on.
            for (int i = 0; i < 10 && !raw->cancel; ++i)
                std::this_thread::sleep_for (std::chrono::milliseconds (50));
            if (!raw->cancel)
            {
                try
                {
                    tmp.deleteRecursively();
                    ok = saveTransposedStems (*jobSong, semitones, tmp, [raw] (double) { return !raw->cancel.load(); }) &&
                         !raw->cancel;
                }
                catch (const std::exception&)
                {
                    ok = false;
                }
                if (ok)
                {
                    dir.deleteRecursively();
                    ok = tmp.moveFileTo (dir);
                }
                if (!ok) tmp.deleteRecursively();
            }
            const auto songFolder = jobSong->folder;
            raw->finished = true;
            juce::MessageManager::callAsync (
                [sh, id, dir, songFolder, ok]
                {
                    const std::lock_guard<std::mutex> lock (sh->mutex);
                    if (sh->owner != nullptr) sh->owner->finish (id, dir, songFolder, ok);
                });
        });
    jobs.push_back (std::move (job));
    if (changed) changed();
}
} // namespace juststem
