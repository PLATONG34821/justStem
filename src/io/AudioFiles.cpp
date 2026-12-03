#include "AudioFiles.h"
#include "../core/Resampler.h"
#include "M4aDecoder.h"

#include <FLAC/stream_encoder.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <thread>

namespace juststem
{
namespace
{
/** The same set of readers on every OS (no CoreAudio / Media Foundation). M4A and MP3 use FFmpeg. */
juce::AudioFormatManager& formats()
{
    static juce::AudioFormatManager fm;
    static const bool registered = []
    {
        fm.registerFormat (new juce::WavAudioFormat(), true);
        fm.registerFormat (new juce::AiffAudioFormat(), false);
        fm.registerFormat (new juce::FlacAudioFormat(), false);
        fm.registerFormat (new juce::OggVorbisAudioFormat(), false);
        return true;
    }();
    juce::ignoreUnused (registered);
    return fm;
}

constexpr double minAudioSampleRate = 8000.0, maxAudioSampleRate = 384000.0;
constexpr juce::int64 maxDecodedSamples = 500'000'000;

DecodedAudio readWithJuce (const juce::File& file, double maxSeconds)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));
    if (reader == nullptr)
        return decodeMp3 (file, maxSeconds);
    if (!std::isfinite (reader->sampleRate) || reader->sampleRate <= 0 || reader->lengthInSamples <= 0 ||
        reader->numChannels == 0)
        throw std::runtime_error ("The audio file is empty");
    if (reader->sampleRate < minAudioSampleRate || reader->sampleRate > maxAudioSampleRate)
        throw std::runtime_error ("Unsupported sample rate in \"" + file.getFileName().toStdString() + "\"");
    if ((double) reader->lengthInSamples / reader->sampleRate > maxSeconds ||
        reader->lengthInSamples > maxDecodedSamples)
        throw songTooLong (maxSeconds);

    const int n = (int) reader->lengthInSamples;
    const int ch = (int) reader->numChannels;
    // Only the first two channels are kept, so only those are read (a long 5.1 file would fill GBs).
    juce::AudioBuffer<float> buf (std::clamp (ch, 1, 2), n);
    reader->read (&buf, 0, n, 0, true, ch > 1);

    // Stereo keeps L/R; mono is copied to both; more channels: the first two.
    DecodedAudio out;
    out.sampleRate = reader->sampleRate;
    const float* l = buf.getReadPointer (0);
    const float* r = buf.getReadPointer (ch > 1 ? 1 : 0);
    out.left.assign (l, l + n);
    out.right.assign (r, r + n);
    return out;
}
} // namespace

std::runtime_error songTooLong (double maxSeconds)
{
    return std::runtime_error ("Songs longer than " + std::to_string ((int) (maxSeconds / 60)) +
                               " minutes aren't supported");
}

juce::String supportedAudioWildcards() { return formats().getWildcardForAllFormats() + ";*.mp3;*.m4a;*.mp4;*.m4b"; }

juce::String describeAudioFile (const juce::File& file)
{
    if (isMp4File (file)) return "M4A (AAC)";
    std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));
    if (reader == nullptr) return file.getFileExtension().trimCharactersAtStart (".").toUpperCase();
    const double rate = reader->sampleRate;
    const auto rateText = juce::String (rate / 1000.0, std::fmod (rate, 1000.0) == 0 ? 0 : 1) + " kHz";
    const auto channels = reader->numChannels == 1   ? juce::String ("mono")
                          : reader->numChannels == 2 ? juce::String ("stereo")
                                                     : juce::String (reader->numChannels) + " channels";
    auto text = reader->getFormatName().upToFirstOccurrenceOf (" ", false, false) + ", " + rateText + ", " + channels;
    if (!reader->usesFloatingPointData && reader->bitsPerSample > 0 && !file.hasFileExtension ("mp3;ogg"))
        text << ", " << (int) reader->bitsPerSample << "-bit";
    return text;
}

StereoAudio loadAudioFile (const juce::File& file, double maxSeconds)
{
    auto decoded = isMp4File (file) ? decodeM4a (file, maxSeconds) : readWithJuce (file, maxSeconds);
    if (!std::isfinite (decoded.sampleRate) || decoded.sampleRate <= 0 || decoded.left.empty())
        throw std::runtime_error ("The audio file is empty");
    if (decoded.sampleRate < minAudioSampleRate || decoded.sampleRate > maxAudioSampleRate)
        throw std::runtime_error ("Unsupported sample rate in \"" + file.getFileName().toStdString() + "\"");
    if ((double) decoded.left.size() / decoded.sampleRate > maxSeconds ||
        decoded.left.size() > (std::size_t) maxDecodedSamples)
        throw songTooLong (maxSeconds);

    // 32-bit float bounces can carry NaN/Inf samples, which would poison resampling, FFTs and scaling.
    for (float& v : decoded.left)
        if (!std::isfinite (v)) v = 0.0f;
    for (float& v : decoded.right)
        if (!std::isfinite (v)) v = 0.0f;

    const int inRate = (int) std::lround (decoded.sampleRate);
    if (inRate != sampleRate) resampleStereo (decoded.left, decoded.right, inRate, sampleRate);
    return { std::move (decoded.left), std::move (decoded.right) };
}

bool writeWav (const juce::File& file, const StereoAudio& audio, int bitsPerSample,
               const std::function<bool()>& shouldContinue)
{
    juce::WavAudioFormat format;
    juce::TemporaryFile temp (file);
    std::unique_ptr<juce::OutputStream> stream (temp.getFile().createOutputStream());
    if (stream == nullptr) throw std::runtime_error ("Can't write " + file.getFullPathName().toStdString());
    auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                      .withSampleRate (sampleRate)
                                                      .withNumChannels (2)
                                                      .withBitsPerSample (bitsPerSample));
    if (writer == nullptr)
        throw std::runtime_error ("Can't create a " + format.getFormatName().toStdString() + " writer");
    constexpr std::size_t chunk = 65536;
    const std::size_t total = std::min (audio.left.size(), audio.right.size());
    for (std::size_t done = 0; done < total; done += chunk)
    {
        if (shouldContinue && !shouldContinue())
        {
            writer.reset();
            return false;
        }
        const int n = (int) std::min (chunk, total - done);
        const float* channels[]{ audio.left.data() + done, audio.right.data() + done };
        if (!writer->writeFromFloatArrays (channels, 2, n))
            throw std::runtime_error ("Error while writing " + file.getFullPathName().toStdString());
    }
    writer.reset();
    if (!temp.overwriteTargetFileWithTemporary())
        throw std::runtime_error ("Can't write " + file.getFullPathName().toStdString());
    return true;
}

void writeFlac (const juce::File& file, const StereoAudio& audio, int bitsPerSample)
{
    juce::TemporaryFile temp (file);
    std::unique_ptr<FLAC__StreamEncoder, decltype (&FLAC__stream_encoder_delete)> encoder (
        FLAC__stream_encoder_new(), FLAC__stream_encoder_delete);
    const auto count = std::min (audio.left.size(), audio.right.size());
    const auto bits = std::min (bitsPerSample, 24);
    const auto fail = [&] { throw std::runtime_error ("Can't write " + file.getFullPathName().toStdString()); };
    auto* enc = encoder.get();
    if (!enc || !FLAC__stream_encoder_set_channels (enc, 2)
        || !FLAC__stream_encoder_set_sample_rate (enc, sampleRate)
        || !FLAC__stream_encoder_set_bits_per_sample (enc, bits)
        || !FLAC__stream_encoder_set_compression_level (enc, 5)
        || !FLAC__stream_encoder_set_loose_mid_side_stereo (enc, true)
        || !FLAC__stream_encoder_set_total_samples_estimate (enc, count))
        fail();

    // Keep small writes single-threaded; cap per-stem workers for long sessions.
    if (count >= 5 * sampleRate)
        (void) FLAC__stream_encoder_set_num_threads (enc, std::clamp (std::thread::hardware_concurrency(), 1u, 4u));
    if (FLAC__stream_encoder_init_file (enc, temp.getFile().getFullPathName().toRawUTF8(), nullptr, nullptr)
        != FLAC__STREAM_ENCODER_INIT_STATUS_OK)
        fail();

    constexpr std::size_t chunk = 16384;
    std::vector<FLAC__int32> pcm (2 * std::min (chunk, count));
    const auto quantize = [bits] (float sample)
    {
        const auto scaled = sample <= -1.0f ? std::numeric_limits<int>::min()
                            : sample >= 1.0f ? std::numeric_limits<int>::max()
                            : std::isfinite (sample) ? juce::roundToInt (std::numeric_limits<int>::max() * double (sample))
                            : 0;
        return scaled >> (32 - bits);
    };
    for (std::size_t start = 0; start < count; start += chunk)
    {
        const auto size = std::min (chunk, count - start);
        for (std::size_t i = 0; i < size; ++i)
        {
            pcm[2 * i] = quantize (audio.left[start + i]);
            pcm[2 * i + 1] = quantize (audio.right[start + i]);
        }
        if (!FLAC__stream_encoder_process_interleaved (enc, pcm.data(), (unsigned) size))
            fail();
    }
    if (!FLAC__stream_encoder_finish (enc) || !temp.overwriteTargetFileWithTemporary())
        fail();
}
} // namespace juststem

namespace juststem
{
namespace
{
void writeMidiFile (const juce::File& file, const juce::MidiFile& midi)
{
    juce::TemporaryFile temp (file);
    {
        juce::FileOutputStream out (temp.getFile());
        if (!out.openedOk() || !midi.writeTo (out) || (out.flush(), out.getStatus().failed()))
            throw std::runtime_error ("Can't write " + file.getFullPathName().toStdString());
    }
    if (!temp.overwriteTargetFileWithTemporary())
        throw std::runtime_error ("Can't write " + file.getFullPathName().toStdString());
}
} // namespace

void writeMidi (const juce::File& file, const Transcription& notes, double bpm, const juce::String& trackName,
                int program)
{
    constexpr int ticksPerQuarter = 960;
    if (!(bpm > 0)) bpm = 120;
    const double ticksPerSecond = bpm / 60.0 * ticksPerQuarter;
    auto ticks = [&] (double seconds) { return std::round (seconds * ticksPerSecond); };

    juce::MidiMessageSequence track;
    track.addEvent (juce::MidiMessage::textMetaEvent (3, trackName)); // track name
    track.addEvent (juce::MidiMessage::tempoMetaEvent (juce::roundToInt (60'000'000.0 / bpm)));
    track.addEvent (juce::MidiMessage::programChange (1, program));
    for (const auto& n : notes.notes)
    {
        // At least a tick long, or a DAW may drop it.
        const double on = ticks (n.start), off = std::max (on + 1, ticks (n.end));
        track.addEvent (juce::MidiMessage::noteOn (1, n.pitch, (juce::uint8) n.velocity), on);
        track.addEvent (juce::MidiMessage::noteOff (1, n.pitch), off);
    }
    for (const auto& p : notes.pedals)
    {
        const double on = ticks (p.start), off = std::max (on + 1, ticks (p.end));
        track.addEvent (juce::MidiMessage::controllerEvent (1, p.controller, p.value), on);
        track.addEvent (juce::MidiMessage::controllerEvent (1, p.controller, 0), off);
    }
    track.updateMatchedPairs();
    track.sort(); // stable: a note ending where the next on its key starts stays before it
    track.addEvent (juce::MidiMessage::endOfTrack(), track.getEndTime());

    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (ticksPerQuarter);
    midi.addTrack (track);
    writeMidiFile (file, midi);
}

void writeTransposedMidi (const juce::File& from, const juce::File& to, int semitones)
{
    juce::FileInputStream in (from);
    juce::MidiFile midi;
    if (!in.openedOk() || !midi.readFrom (in))
        throw std::runtime_error ("Can't read " + from.getFullPathName().toStdString());
    juce::MidiFile shifted;
    shifted.setTicksPerQuarterNote (midi.getTimeFormat());
    for (int t = 0; t < midi.getNumTracks(); ++t)
    {
        juce::MidiMessageSequence track;
        for (const auto* e : *midi.getTrack (t))
        {
            auto m = e->message;
            if (m.isNoteOnOrOff())
            {
                const int note = m.getNoteNumber() + semitones;
                if (note < 0 || note > 127) continue;
                m.setNoteNumber (note);
            }
            track.addEvent (m);
        }
        shifted.addTrack (track);
    }
    writeMidiFile (to, shifted);
}
} // namespace juststem
