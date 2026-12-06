#include "SongResult.h"
#include "../core/Pitch.h"
#include "../core/PitchShift.h"
#include "../io/AppPaths.h"
#include "../io/AudioFiles.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <future>
#include <stdexcept>
#include <vector>

namespace juststem
{
namespace
{
/** Adds `stem` into `sum` (the instrumental, or the full mix), growing it to fit. */
void addInto (StereoAudio& sum, const StereoAudio& stem)
{
    sum.left.resize (std::max (sum.size(), stem.size()), 0.0f);
    sum.right.resize (sum.left.size(), 0.0f);
    if (stem.size() == 0) return;
    juce::FloatVectorOperations::add (sum.left.data(), stem.left.data(), stem.size());
    juce::FloatVectorOperations::add (sum.right.data(), stem.right.data(), stem.size());
}

/** The left channel's bytes, then the right's, without copying the song (300 MB at 15 minutes). */
class StereoBytes final : public juce::InputStream
{
public:
    explicit StereoBytes (const StereoAudio& a) : audio (a) {}

    juce::int64 getTotalLength() override { return bytes (audio.left) + bytes (audio.right); }
    bool isExhausted() override { return pos >= getTotalLength(); }
    juce::int64 getPosition() override { return pos; }
    bool setPosition (juce::int64 p) override
    {
        pos = juce::jlimit ((juce::int64) 0, getTotalLength(), p);
        return true;
    }

    // Fills `dest` across the left/right boundary: SHA256 takes a short read as the end.
    int read (void* dest, int maxBytes) override
    {
        int done = 0;
        while (done < maxBytes && !isExhausted())
        {
            const bool right = pos >= bytes (audio.left);
            const auto& channel = right ? audio.right : audio.left;
            const auto offset = right ? pos - bytes (audio.left) : pos;
            const int n = (int) std::min<juce::int64> (maxBytes - done, bytes (channel) - offset);
            std::memcpy (static_cast<char*> (dest) + done, reinterpret_cast<const char*> (channel.data()) + offset,
                         (std::size_t) n);
            done += n;
            pos += n;
        }
        return done;
    }

private:
    static juce::int64 bytes (const std::vector<float>& v) { return (juce::int64) (v.size() * sizeof (float)); }

    const StereoAudio& audio;
    juce::int64 pos = 0;
};
} // namespace

juce::String audioFingerprint (const StereoAudio& audio)
{
    StereoBytes stream (audio);
    return juce::SHA256 (stream).toHexString();
}

juce::File findSavedSong (const juce::String& audioHash, const juce::String& model)
{
    if (audioHash.isEmpty()) return {};
    for (const auto& entry : juce::RangedDirectoryIterator (paths::stems(), false, "*", juce::File::findDirectories))
    {
        SongResult saved;
        saved.folder = entry.getFile();
        const auto info = juce::JSON::parse (saved.infoFile());
        if (!info.isObject() || info["audioHash"].toString() != audioHash || info["model"].toString() != model)
            continue;
        bool complete = saved.instrumentalFile().existsAsFile();
        for (auto stem : stemOrder)
            complete = complete && saved.stemFile (stem).existsAsFile();
        if (complete) return saved.folder;
    }
    return {};
}

void saveSong (const SongResult& song)
{
    StereoAudio mix;
    for (auto stem : stemOrder)
    {
        const auto& s = song.stems.at (stem);
        writeFlac (song.folder.getChildFile (juce::String (stemFileName (stem))), s);
        if (stem != Stem::Vocals) addInto (mix, s);
    }
    writeFlac (song.folder.getChildFile ("instrumental.flac"), mix);
    addInto (mix, song.stems.at (Stem::Vocals));
    writeFlac (song.folder.getChildFile ("full mix.flac"), mix);
    saveInfo (song);
}

namespace
{
/** The song's MIDI files into `dir`, moved by `semitones`. */
void saveMidi (const SongResult& song, const juce::File& dir, int semitones)
{
    for (const auto& m : midiStems)
        if (const auto from = song.midiFile (m.stem); from.existsAsFile())
        {
            const auto to = dir.getChildFile (from.getFileName());
            if (semitones != 0)
                writeTransposedMidi (from, to, semitones);
            else if (!from.copyFileTo (to))
                throw std::runtime_error ("Couldn't write " + to.getFullPathName().toStdString());
        }
}
} // namespace

bool copyStems (const SongResult& song, const juce::File& dir, const std::function<bool (double)>& progress)
{
    if (!dir.createDirectory()) throw std::runtime_error ("Couldn't create " + dir.getFullPathName().toStdString());
    // From the stems in memory (the saved ones are FLAC; WAV opens in every DAW).
    constexpr double files = numStems + 2;
    StereoAudio mix;
    for (std::size_t i = 0; i < stemOrder.size(); ++i)
    {
        const double p = (double) i / files;
        if (!progress (p)) return false;
        const auto stem = stemOrder[i];
        const auto& s = song.stems.at (stem);
        if (!writeWav (dir.getChildFile (juce::String (stemWavName (stem))), s, 24, [&] { return progress (p); }))
            return false;
        if (stem != Stem::Vocals) addInto (mix, s);
    }
    const double pInst = (double) numStems / files;
    if (!progress (pInst)) return false;
    if (!writeWav (dir.getChildFile ("instrumental.wav"), mix, 24, [&] { return progress (pInst); })) return false;
    const double pMix = (double) (numStems + 1) / files;
    if (!progress (pMix)) return false;
    addInto (mix, song.stems.at (Stem::Vocals));
    if (!writeWav (dir.getChildFile ("full mix.wav"), mix, 24, [&] { return progress (pMix); })) return false;
    saveMidi (song, dir, 0);
    progress (1.0);
    return true;
}

bool saveTransposedStems (const SongResult& song, int semitones, const juce::File& dir,
                          const std::function<bool (double)>& progress)
{
    if (!dir.createDirectory()) throw std::runtime_error ("Couldn't create " + dir.getFullPathName().toStdString());

    // Drums stay unshifted; the 5 pitched stems are independent, so a few are shifted at once (three
    // at a time, which keeps the extra memory to three shifted stems). They're written in order on this
    // thread, which also reports the progress and passes a cancel on to the threads.
    constexpr std::array<Stem, numStems - 1> pitchedStems{ Stem::Vocals, Stem::Bass, Stem::Guitar, Stem::Piano,
                                                           Stem::Other };
    constexpr std::size_t atOnce = 3;
    std::array<std::atomic<double>, pitchedStems.size()> fraction{};
    std::atomic<bool> cancelled{ false };
    std::array<std::future<StereoAudio>, pitchedStems.size()> shifting;
    // However this returns (done, cancelled, or an error writing), shifting still going stops before
    // `shifting` waits for it.
    const juce::ScopeGuard stopOnExit{ [&cancelled] { cancelled = true; } };
    auto start = [&] (std::size_t i)
    {
        shifting[i] = std::async (std::launch::async,
                                  [&, i]
                                  {
                                      return pitchShift (song.stems.at (pitchedStems[i]), (float) semitones, sampleRate,
                                                         [&, i] (double f)
                                                         {
                                                             fraction[i] = f;
                                                             return !cancelled.load();
                                                         },
                                                         pitchedStems[i] == Stem::Vocals); // a voice keeps its timbre
                                  });
    };
    auto report = [&]
    {
        double sum = 0;
        for (const auto& f : fraction)
            sum += f.load();
        if (!progress (0.9 * sum / (double) pitchedStems.size())) cancelled = true;
    };
    for (std::size_t i = 0; i < std::min (atOnce, pitchedStems.size()); ++i)
        start (i);

    StemMap shiftedStems;
    shiftedStems[Stem::Drums] = song.stems.at (Stem::Drums);
    for (std::size_t i = 0; i < pitchedStems.size(); ++i)
    {
        while (shifting[i].wait_for (std::chrono::milliseconds (100)) != std::future_status::ready)
            report();
        auto shifted = shifting[i].get();
        if (cancelled) return false; // the other threads stop at their next progress check
        if (i + atOnce < pitchedStems.size()) start (i + atOnce);
        shiftedStems[pitchedStems[i]] = std::move (shifted);
        report();
    }

    // Shifting changes phase relationships and can push stems or mixes past full scale.
    if (!progress (0.9)) return false;
    fitUnderFullScale (shiftedStems);

    StereoAudio mix;
    constexpr double writeSteps = numStems + 2;
    for (std::size_t i = 0; i < stemOrder.size(); ++i)
    {
        const double p = 0.9 + 0.1 * (double) i / writeSteps;
        if (!progress (p)) return false;
        const auto stem = stemOrder[i];
        if (!writeWav (dir.getChildFile (juce::String (stemWavName (stem))), shiftedStems.at (stem), 24,
                       [&] { return progress (p); }))
            return false;
        if (stem != Stem::Vocals) addInto (mix, shiftedStems.extract (stem).mapped());
    }
    const double pInst = 0.9 + 0.1 * (double) numStems / writeSteps;
    if (!progress (pInst)) return false;
    if (!writeWav (dir.getChildFile ("instrumental.wav"), mix, 24, [&] { return progress (pInst); })) return false;
    const double pMix = 0.9 + 0.1 * (double) (numStems + 1) / writeSteps;
    if (!progress (pMix)) return false;
    addInto (mix, shiftedStems.extract (Stem::Vocals).mapped());
    if (!writeWav (dir.getChildFile ("full mix.wav"), mix, 24, [&] { return progress (pMix); })) return false;
    saveMidi (song, dir, semitones);
    progress (1.0);
    return true;
}

void saveInfo (const SongResult& song)
{
    const auto& a = song.analysis;
    auto info = std::make_unique<juce::DynamicObject>();
    info->setProperty ("version", 1);
    info->setProperty ("title", song.title);
    info->setProperty ("durationSeconds", song.durationSeconds);
    info->setProperty ("model", song.model);
    info->setProperty ("audioHash", song.audioHash);
    info->setProperty ("keyTonic", a.key.tonic);
    info->setProperty ("keyMinor", a.key.minor);
    info->setProperty ("keyConfidence", a.key.confidence);
    info->setProperty ("keyVotes", a.key.votes);
    info->setProperty ("tuningCents", a.key.tuningCents);
    info->setProperty ("bpm", a.tempo.bpm);
    info->setProperty ("lufs", a.loudness.integratedLufs);
    info->setProperty ("peakDb", a.loudness.samplePeakDb);
    if (a.loudness.truePeakDb) info->setProperty ("truePeakDb", *a.loudness.truePeakDb);
    if (a.loudness.loudnessRangeLu) info->setProperty ("loudnessRangeLu", *a.loudness.loudnessRangeLu);
    juce::Array<juce::var> beats, chords;
    for (double b : a.chords.beats)
        beats.add (std::round (b * 1000.0) / 1000.0);
    for (const auto& seg : a.chords.segments) // [start, end, root, quality, bass]; root -1 = no chord
        chords.add (juce::Array<juce::var>{ std::round (seg.start * 1000.0) / 1000.0,
                                            std::round (seg.end * 1000.0) / 1000.0, seg.chord.root,
                                            (int) seg.chord.quality, seg.chord.bass });
    info->setProperty ("beats", beats);
    info->setProperty ("firstDownbeat", a.chords.firstDownbeat);
    info->setProperty ("chords", chords);
    song.infoFile().replaceWithText (juce::JSON::toString (juce::var (info.release())));
}

std::shared_ptr<SongResult> loadSong (const juce::File& folder, const std::atomic<bool>* cancel)
{
    auto song = std::make_shared<SongResult>();
    song->folder = folder;
    const auto info = juce::JSON::parse (song->infoFile());
    if (!info.isObject()) throw std::runtime_error ("The saved stems for this session were moved or deleted");

    auto finiteOr = [] (double v, double fallback) { return std::isfinite (v) ? v : fallback; };
    auto& a = song->analysis;
    song->title = info["title"].toString();
    song->durationSeconds = std::max (0.0, finiteOr ((double) info["durationSeconds"], 0.0));
    song->model = info["model"].toString();
    song->audioHash = info["audioHash"].toString();
    // info.json can be edited or damaged: values used as indices are brought into range.
    const auto pitchClass = [] (int p) { return p < 0 ? -1 : wrapPitchClass (p); }; // -1: none
    a.key.tonic = wrapPitchClass ((int) info["keyTonic"]);
    a.key.minor = (bool) info["keyMinor"];
    a.key.confidence = (float) juce::jlimit (0.0, 1.0, finiteOr ((double) info["keyConfidence"], 0.0));
    a.key.votes = juce::jlimit (0, 3, (int) info["keyVotes"]);
    a.key.tuningCents = (float) juce::jlimit (-100.0, 100.0, finiteOr ((double) info["tuningCents"], 0.0));
    const double rawBpm = finiteOr ((double) info["bpm"], 0.0);
    a.tempo.bpm = (rawBpm >= 0.0 && rawBpm <= 400.0) ? (float) rawBpm : 0.0f;
    a.loudness.integratedLufs = (float) juce::jlimit (-120.0, 24.0, finiteOr ((double) info["lufs"], -70.0));
    a.loudness.samplePeakDb = (float) juce::jlimit (-120.0, 24.0, finiteOr ((double) info["peakDb"], -100.0));
    auto optionalMetric = [&info] (const char* key, double min, double max) -> std::optional<float>
    {
        const auto& stored = info[key];
        if (!stored.isDouble() && !stored.isInt() && !stored.isInt64()) return std::nullopt;
        const auto value = static_cast<double> (stored);
        if (!std::isfinite (value)) return std::nullopt;
        return static_cast<float> (std::clamp (value, min, max));
    };
    a.loudness.truePeakDb = optionalMetric ("truePeakDb", -200.0, 24.0);
    a.loudness.loudnessRangeLu = optionalMetric ("loudnessRangeLu", 0.0, 120.0);
    if (const auto* beats = info["beats"].getArray())
    {
        double prevBeat = -1.0;
        for (const auto& b : *beats)
        {
            const double t = (double) b;
            if (std::isfinite (t) && t >= 0.0 && t <= 36000.0 && t > prevBeat)
            {
                a.chords.beats.push_back (t);
                prevBeat = t;
            }
        }
    }
    a.chords.firstDownbeat = juce::jlimit (0, ChordResult::beatsPerBar - 1, (int) info["firstDownbeat"]);
    if (const auto* chords = info["chords"].getArray())
    {
        for (const auto& c : *chords)
            if (c.size() == 5)
            {
                const double start = (double) c[0], end = (double) c[1];
                if (!std::isfinite (start) || !std::isfinite (end) || start < 0.0 || end <= start || end > 36000.0)
                    continue;
                a.chords.segments.push_back (
                    { start, end,
                      { pitchClass ((int) c[2]), (ChordQuality) juce::jlimit (0, numChordQualities - 1, (int) c[3]),
                        pitchClass ((int) c[4]) } });
            }
        std::sort (a.chords.segments.begin(), a.chords.segments.end(),
                   [] (const auto& x, const auto& y) { return x.start < y.start; });
    }

    for (auto stem : stemOrder)
    {
        if (cancel != nullptr && cancel->load()) throw std::runtime_error ("cancelled");
        song->stems[stem] = loadAudioFile (song->stemFile (stem));
    }
    // A stem edited outside justStem (trimmed, or bounced again) can come back shorter or longer than
    // the others: pad them all to the longest, so they still play and export in step.
    std::size_t longest = 0;
    for (const auto& [stem, audio] : song->stems)
        longest = std::max (longest, audio.size());
    for (auto& [stem, audio] : song->stems)
    {
        audio.left.resize (longest, 0.0f);
        audio.right.resize (longest, 0.0f);
    }
    song->durationSeconds = (double) longest / sampleRate;

    // Songs saved before 0.0.5 have no full mix.flac: make it, to drag the whole song onto a track. Written
    // aside and moved in, as another justStem may load the song meanwhile. Not being able to write it
    // (e.g. a read-only folder) only leaves the Full mix row without a file.
    if (!song->fullMixFile().existsAsFile())
    {
        StereoAudio fullMix;
        for (const auto& [stem, audio] : song->stems)
            addInto (fullMix, audio);
        try
        {
            writeFlac (folder.getChildFile ("full mix.flac"), fullMix);
        }
        catch (const std::exception&)
        {
        }
    }
    return song;
}
} // namespace juststem
