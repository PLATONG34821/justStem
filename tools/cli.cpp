// juststem_cli: test the separation engine outside a DAW.
//   juststem_cli selftest <model.onnx> [seconds] [overlap]
//   juststem_cli separate <model.onnx> <input audio> <output folder>
//   juststem_cli import <YouTube link | audio file> <output.wav>
//   juststem_cli analyze-selftest
//   juststem_cli analyze <audio file> [model.onnx]   (with a model: analyse the separated stems)
//   juststem_cli chords <song folder>                 (stems saved by the plug-in)
//   juststem_cli midi-selftest <models folder>
//   juststem_cli midi <song folder> <models folder> <output folder> [bpm]   (macOS: downloads the Core ML model if missing)
//       (MIDI of the vocals, bass, guitar, piano and other stems; the folder has the transkun_piano files)
// The self-tests are in tools/selftest.cpp.
#include "cli.h"
#include "../src/core/Analysis.h"
#include "../src/core/Transcriber.h"
#include "../src/io/AppPaths.h"
#include "../src/io/AudioFiles.h"
#include "../src/io/ToolInstaller.h"
#include "../src/io/YouTube.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <CLI/CLI.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>

using namespace juststem;

/** A path from the command line (UTF-8; relative to the current folder unless absolute). */
static juce::File fileArg (const std::string& arg)
{
    return juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (arg.c_str()));
}

/** Developer tools keep their own CoreML cache, so they don't add copies to the plug-in's. */
std::string devCoremlCache()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory)
        .getChildFile ("juststem-coreml-cache")
        .getFullPathName()
        .toStdString();
}

void printProgress (const SeparationProgress& p)
{
    std::fprintf (stderr, "\r  [%s] segment %d/%d, eta %.0fs   ", backendName (p.backend), p.segment, p.totalSegments,
                  p.etaSeconds);
}

static int separateFile (const std::string& model, const juce::File& in, const juce::File& outDir)
{
    const auto mix = loadAudioFile (in);
    Separator sep (model, devCoremlCache());
    std::atomic<bool> cancel{ false };
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    auto stems = sep.separate (mix, printProgress, cancel);
    const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
    const double length = (double) mix.size() / sampleRate;
    const double rate = secs > 0 ? length / secs : 0.0;
    std::fprintf (stderr, "\n%.1fs for %.1fs of audio on %s (%.2fx realtime)\n", secs, length,
                  backendName (sep.backend()), rate);
    if (const float db = fitUnderFullScale (stems); db < 0)
        std::fprintf (stderr, "lowered all stems by %.2f dB so they don't clip\n", -db);

    outDir.createDirectory();
    for (const auto& [stem, audio] : stems)
    {
        const auto file = outDir.getChildFile (juce::String (stemFileName (stem)));
        writeFlac (file, audio);
        std::printf ("wrote %s\n", file.getFullPathName().toRawUTF8());
    }
    return 0;
}

static int importSong (const juce::String& source, const juce::File& outWav)
{
    std::atomic<bool> cancel{ false };
    juce::File file = juce::File::getCurrentWorkingDirectory().getChildFile (source);
    DownloadedAudio dl; // deleted (with its folder) when this returns
    if (isYouTubeLink (source))
    {
        dl = downloadYouTubeAudio (
            source,
            [] (const juce::String& status, double f)
            {
                std::fprintf (stderr, "\r  %s %s   ", status.toRawUTF8(),
                              f >= 0 ? (juce::String (juce::roundToInt (f * 100)) + "%").toRawUTF8() : "...");
            },
            cancel);
        std::fprintf (stderr, "\n");
        file = dl.file;
    }
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    auto audio = loadAudioFile (file);
    std::printf ("title: %s\nsource: %s\ndecoded %.1f s of audio in %.0f ms\n", dl.title.toRawUTF8(),
                 file.getFullPathName().toRawUTF8(), audio.size() / (double) sampleRate,
                 juce::Time::getMillisecondCounterHiRes() - t0);

    writeWav (outWav, audio, 16);
    std::printf ("wrote %s\n", outWav.getFullPathName().toRawUTF8());
    return 0;
}

static int analyzeFile (const juce::File& in, const std::string& model)
{
    const auto audio = loadAudioFile (in);
    StemMap stems; // empty: analyse the mix alone
    if (!model.empty())
    {
        Separator sep (model, devCoremlCache());
        std::atomic<bool> cancel{ false };
        stems = sep.separate (audio, printProgress, cancel);
        std::fprintf (stderr, "\n");
    }
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const auto analysis = analyzeSong (audio, stems);
    const auto& [key, tempo, loud, chords] = analysis;
    std::printf ("analysed in %.0f ms\n", juce::Time::getMillisecondCounterHiRes() - t0);
    std::printf ("key: %s (relative %s, Camelot %s), confidence %.2f, %d/3 profiles agree, tuning %+.0f cents\n",
                 key.name().c_str(), key.relative().name().c_str(), key.camelot().c_str(), key.confidence, key.votes,
                 key.tuningCents);
    std::printf ("tempo: %.2f BPM (half %.2f, double %.2f)\n", tempo.bpm, tempo.bpm / 2, tempo.bpm * 2);
    std::printf ("loudness: %.1f LUFS, sample peak %.1f dBFS", loud.integratedLufs, loud.samplePeakDb);
    if (loud.truePeakDb) std::printf (", true peak %.1f dBTP", *loud.truePeakDb);
    if (loud.loudnessRangeLu) std::printf (", loudness range %.1f LU", *loud.loudnessRangeLu);
    std::printf ("\n");
    std::printf ("chords:\n%s", chordChart (chords, (double) audio.size() / sampleRate, key).c_str());
    return 0;
}

/** Analyse a song folder written by the plug-in (its stem files), without separating again. */
static int analyzeFolder (const juce::File& folder)
{
    StemMap stems;
    StereoAudio mix;
    for (auto stem : stemOrder)
    {
        auto file = folder.getChildFile (juce::String (stemFileName (stem)));
        if (!file.existsAsFile()) file = folder.getChildFile (juce::String (stemWavName (stem))); // saved before 0.0.3
        auto audio = loadAudioFile (file);
        mix.left.resize (std::max (mix.size(), audio.size()), 0.0f);
        mix.right.resize (mix.left.size(), 0.0f);
        for (std::size_t i = 0; i < audio.size(); ++i)
        {
            mix.left[i] += audio.left[i];
            mix.right[i] += audio.right[i];
        }
        stems[stem] = std::move (audio);
    }
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const auto a = analyzeSong (mix, stems);
    std::printf ("analysed in %.0f ms\nkey %s, %.2f BPM, %zu beats, first downbeat = beat %d, %zu chord segments\n%s",
                 juce::Time::getMillisecondCounterHiRes() - t0, a.key.name().c_str(), a.tempo.bpm,
                 a.chords.beats.size(), a.chords.firstDownbeat, a.chords.segments.size(),
                 chordChart (a.chords, (double) mix.size() / sampleRate, a.key).c_str());
    return 0;
}

/** MIDI from a song folder's stems, timing each model. */
static int midiFolder (const juce::File& folder, const juce::File& models, const juce::File& outDir, double bpm)
{
    outDir.createDirectory();
    std::atomic<bool> cancel{ false };
#if JUCE_MAC
    // The Core ML model, downloaded like the plug-in does when it's missing.
    try
    {
        ensureModelFolder (models.getChildFile (juce::String (std::string (model::midiCoreMLFile))), {}, cancel);
    }
    catch (const std::exception& e)
    {
        std::printf ("No Core ML model (MIDI on the CPU): %s\n", e.what());
    }
#endif
    for (const auto& m : midiStems)
    {
        auto stemPath = folder.getChildFile (juce::String (stemFileName (m.stem)));
        if (!stemPath.existsAsFile()) stemPath = folder.getChildFile (juce::String (stemWavName (m.stem)));
        const auto audio = loadAudioFile (stemPath);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto t = transcribe (
            models.getChildFile (juce::String (std::string (model::midiModelFile))).getFullPathName().toStdString(),
            audio, [&] (double f)
            { std::fprintf (stderr, "\r  %s %3d%%", stemMidiName (m.stem).data(), juce::roundToInt (f * 100)); },
            cancel, devCoremlCache());
        const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        const auto file = outDir.getChildFile (juce::String (stemMidiName (m.stem)));
        writeMidi (file, t, bpm, juce::String (std::string (stemName (m.stem))), m.program);
        const double rate = secs > 0 ? (double) audio.size() / sampleRate / secs : 0.0;
        std::printf ("\r%-7s %5zu notes, %3zu pedal presses in %5.1f s (%.0fx realtime, %s) -> %s\n",
                     std::string (stemName (m.stem)).c_str(), t.notes.size(), t.pedals.size(), secs, rate,
                     backendName (t.backend), file.getFullPathName().toRawUTF8());
        if (!t.fallbackReason.empty()) std::printf ("        GPU failed: %s\n", t.fallbackReason.c_str());
    }
    return 0;
}

int main (int argc, char** argv)
{
    CLI::App app{ "Separate, import and analyze audio", "juststem_cli" };
    app.require_subcommand (1);
    std::string input, model, output;
    int seconds = 12;
    float overlap = 0.0f;
    double bpm = 120.0;

    auto& analyze = *app.add_subcommand ("analyze", "Analyze an audio file");
    analyze.add_option ("audio", input)->required();
    analyze.add_option ("model", model);
    auto& chords = *app.add_subcommand ("chords", "Analyze a saved song folder");
    chords.add_option ("folder", input)->required();
    auto& analyzeTest = *app.add_subcommand ("analyze-selftest", "Run analysis and I/O tests");
    auto& selftest = *app.add_subcommand ("selftest", "Run separation on a test signal");
    selftest.add_option ("model", model)->required();
    selftest.add_option ("seconds", seconds)->check (CLI::PositiveNumber);
    selftest.add_option ("overlap", overlap)->check (CLI::Range (0.0f, std::nextafter (0.5f, 0.0f)));
    auto& importCmd = *app.add_subcommand ("import", "Import a file or YouTube URL to WAV");
    importCmd.add_option ("source", input)->required();
    importCmd.add_option ("out.wav", output)->required();
    auto& midiTest = *app.add_subcommand ("midi-selftest", "Run MIDI transcription tests");
    midiTest.add_option ("models", model)->required();
    auto& midi = *app.add_subcommand ("midi", "Transcribe a saved song to MIDI");
    midi.add_option ("song", input)->required();
    midi.add_option ("models", model)->required();
    midi.add_option ("output", output)->required();
    midi.add_option ("bpm", bpm)->check (CLI::PositiveNumber);
    auto& separate = *app.add_subcommand ("separate", "Split a file into stems");
    separate.add_option ("model", model)->required();
    separate.add_option ("audio", input)->required();
    separate.add_option ("output", output)->required();

    try
    {
        app.parse (argc, app.ensure_utf8 (argv));
        if (!std::isfinite (overlap)) throw CLI::ValidationError ("overlap", "Must be finite");
        if (!std::isfinite (bpm)) throw CLI::ValidationError ("bpm", "Must be finite");
        if (analyze.parsed()) return analyzeFile (fileArg (input), model);
        if (chords.parsed()) return analyzeFolder (fileArg (input));
        if (analyzeTest.parsed()) return analysisSelftest();
        if (selftest.parsed()) return separationSelftest (model, seconds, overlap);
        if (importCmd.parsed()) return importSong (juce::String::fromUTF8 (input.c_str()), fileArg (output));
        if (midiTest.parsed()) return midiSelftest (fileArg (model).getFullPathName().toStdString());
        if (midi.parsed()) return midiFolder (fileArg (input), fileArg (model), fileArg (output), bpm);
        return separateFile (model, fileArg (input), fileArg (output));
    }
    catch (const CLI::ParseError& e)
    {
        return app.exit (e) == 0 ? 0 : 2;
    }
    catch (const std::exception& e)
    {
        std::fprintf (stderr, "\nerror: %s\n", e.what());
        return 1;
    }
}
