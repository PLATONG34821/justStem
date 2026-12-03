// Shared by the just plug-ins: edit justAudio/shared/tools/host_test.cpp, then run python3 shared/sync.py.
// host_test: loads the INSTALLED (or --vst3 <path>) plug-in (VST3, and AU on macOS) through JUCE's real
// plug-in hosting (the layer DAWs use) and runs the DAW checks every just plug-in must pass:
//   - it loads in each format, and the formats expose the same parameters
//   - noise & bypassed blocks give finite output, and latency stays steady while running
//   - session recall: changed settings (including booleans) -> state -> fresh instance -> same settings and latency
//   - malformed / empty state restoration does not crash or emit non-finite samples
//   - the editor opens, closes, and reopens cleanly at a non-zero size
// The plug-in is named by HOST_TEST_PLUGIN and its AU identifier by HOST_TEST_AU_ID (set in CMake), so the
// same file is shared by the just plug-ins.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "Check.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{

void pumpMs (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

juce::File installedVst3()
{
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
#if JUCE_MAC
    return home.getChildFile ("Library/Audio/Plug-Ins/VST3/" HOST_TEST_PLUGIN ".vst3");
#elif JUCE_WINDOWS
    return juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory)
        .getChildFile ("Common Files/VST3/" HOST_TEST_PLUGIN ".vst3");
#else
    return home.getChildFile (".vst3/" HOST_TEST_PLUGIN ".vst3");
#endif
}

std::unique_ptr<juce::AudioPluginInstance> load (juce::AudioPluginFormatManager& fm, const juce::String& formatName,
                                                 const juce::File& vst3File, double sr, int block)
{
    for (auto* format : fm.getFormats())
    {
        if (format->getName() != formatName) continue;
        juce::OwnedArray<juce::PluginDescription> types;
        format->findAllTypesForFile (types, formatName == "AudioUnit" ? juce::String (HOST_TEST_AU_ID)
                                                                      : vst3File.getFullPathName());
        if (types.isEmpty()) continue;
        juce::String err;
        if (auto inst = fm.createPluginInstance (*types[0], sr, block, err))
        {
            inst->prepareToPlay (sr, block);
            return inst;
        }
        std::printf ("  load error: %s\n", err.toRawUTF8());
    }
    return nullptr;
}

// Runs `seconds` of noise through the plug-in; returns false if any output sample isn't finite.
bool runNoise (juce::AudioPluginInstance& p, double sr, int block, double seconds, bool bypassed = false)
{
    const int channels = juce::jmax (1, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels());
    juce::AudioBuffer<float> buf (channels, block);
    juce::MidiBuffer midi;
    juce::Random rng (42);
    bool finite = true;
    for (int done = 0; done < (int) (seconds * sr); done += block)
    {
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < block; ++i)
                buf.setSample (c, i, 0.25f * (rng.nextFloat() * 2.0f - 1.0f));
        midi.clear();
        if (bypassed)
            p.processBlockBypassed (buf, midi);
        else
            p.processBlock (buf, midi);
        for (int c = 0; c < p.getTotalNumOutputChannels(); ++c)
            for (int i = 0; i < block; ++i)
                finite = finite && std::isfinite (buf.getSample (c, i));
        if ((done / block) % 32 == 0)
            pumpMs (1); // let async parameter / latency updates through, as a host's message thread would
    }
    return finite;
}

// The plug-in's own parameters, without the ones the VST3 wrapper adds (MIDI CC proxies, Program, host Bypass).
juce::Array<juce::AudioProcessorParameter*> ownParams (juce::AudioPluginInstance& p)
{
    juce::Array<juce::AudioProcessorParameter*> out;
    for (auto* prm : p.getParameters())
    {
        const auto name = prm->getName (64);
        if (prm == p.getBypassParameter() || name.startsWith ("MIDI CC ") || name == "Program") continue;
        out.add (prm);
    }
    return out;
}

juce::StringArray paramValues (juce::AudioPluginInstance& p)
{
    juce::StringArray s;
    for (auto* prm : ownParams (p))
        s.add (prm->getName (64) + " = " +
               prm->getCurrentValueAsText()); // as the host shows it: steps and choices snapped
    return s;
}
} // namespace

int main (int argc, char** argv)
{
    juce::File vst3Path = installedVst3();
    bool explicitVst3 = false;
    for (int i = 1; i < argc; ++i)
    {
        const juce::String arg = juce::String::fromUTF8 (argv[i]);
        if (arg == "--vst3" && i + 1 < argc)
        {
            vst3Path = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (argv[++i]));
            explicitVst3 = true;
        }
        else if (!arg.startsWithChar ('-'))
        {
            vst3Path = juce::File::getCurrentWorkingDirectory().getChildFile (arg);
            explicitVst3 = true;
        }
    }

    juce::ScopedJuceInitialiser_GUI gui;
    juce::AudioPluginFormatManager fm;
    juce::addDefaultFormatsToManager (fm);
    constexpr double sr = 48000.0;
    constexpr int block = 512;

    juce::StringArray formats{ "VST3" };
#if JUCE_MAC
    if (!explicitVst3) formats.add ("AudioUnit");
#endif

    juce::StringArray firstParamNames;
    bool haveReference = false;
    for (const auto& fmt : formats)
    {
        std::printf ("%s\n", fmt.toRawUTF8());
        auto p = load (fm, fmt, vst3Path, sr, block);
        check (p != nullptr, "loads through JUCE's " + fmt + " host");
        if (p == nullptr) continue;

        juce::StringArray names;
        for (auto* param : ownParams (*p)) names.add (param->getName (256));
        // Native parameter IDs determine enumeration order in AU; it need not match VST3.
        // Sorting preserves duplicate counts, so missing/extra parameters still fail.
        names.sort (false);
        if (!haveReference)
        {
            firstParamNames = names;
            haveReference = true;
        }
        check (names == firstParamNames, "Parameter names and counts match across formats");
        if (names != firstParamNames)
        {
            std::printf ("    reference: %s\n    actual: %s\n",
                         firstParamNames.joinIntoString (" | ").toRawUTF8(),
                         names.joinIntoString (" | ").toRawUTF8());
        }

        // 1. Audio through it (including bypassed), latency stable while it runs
        bool finite = runNoise (*p, sr, block, 3.0);
        pumpMs (100);
        const int lat = p->getLatencySamples();
        finite = finite && runNoise (*p, sr, block, 1.0);
        pumpMs (100);
        finite = finite && runNoise (*p, sr, block, 0.25, true);
        check (finite, "3 s of noise + bypassed audio give finite output");
        check (lat >= 0 && p->getLatencySamples() == lat,
               "Host sees a steady latency (" + juce::String (lat) + " smp)");

        // 2. Session recall: move every parameter (including 2-step booleans) off default, save, reload
        for (auto* prm : ownParams (*p))
            if (prm->isAutomatable() && !prm->isMetaParameter())
            {
                const float def = prm->getDefaultValue();
                float next = std::fmod (def + 0.37f, 1.0f);
                const int steps = prm->getNumSteps();
                if (prm->isBoolean() || steps == 2)
                    next = def < 0.5f ? 1.0f : 0.0f;
                else if (steps > 2 && steps <= 32)
                {
                    const float step = 1.0f / (float) (steps - 1);
                    next = def + step > 1.0f + 1.0e-4f ? 0.0f : std::min (1.0f, def + step);
                }
                prm->setValueNotifyingHost (next);
            }
        const bool afterChangeFinite = runNoise (*p, sr, block, 0.5);
        pumpMs (200);
        juce::MemoryBlock state;
        p->getStateInformation (state);
        check (afterChangeFinite, "Modified parameter audio stays finite");
        check (state.getSize() > 0, "Saves a non-empty state (" + juce::String ((int) state.getSize()) + " bytes)");

        auto q = load (fm, fmt, vst3Path, sr, block);
        check (q != nullptr, "A fresh instance loads for session recall");
        if (q != nullptr)
        {
            q->setStateInformation (state.getData(), (int) state.getSize());
            const bool recallFinite = runNoise (*q, sr, block, 0.5);
            pumpMs (200);
            const auto before = paramValues (*p), after = paramValues (*q);
            check (recallFinite, "Restored instance emits finite audio");
            check (before == after, "A fresh instance recalls every setting from the state");
            for (int i = 0; i < juce::jmin (before.size(), after.size()); ++i)
                if (before[i] != after[i])
                    std::printf ("    saved %s, restored %s\n", before[i].toRawUTF8(), after[i].toRawUTF8());
            check (q->getLatencySamples() == p->getLatencySamples(),
                   "...and reports the same latency (" + juce::String (q->getLatencySamples()) + " smp)");

            // Corrupt / empty state resilience
            q->setStateInformation (nullptr, 0);
            const char garbage[] = "not-xml-or-valuetree-data";
            q->setStateInformation (garbage, (int) sizeof (garbage));
            check (runNoise (*q, sr, block, 0.25), "Malformed or empty state restore stays stable and finite");
        }

        // 3. Editor through the wrapper (open, close, reopen)
        check (p->hasEditor(), "Plug-in exposes its editor");
        if (p->hasEditor())
        {
            bool edOk = true;
            int w = 0, h = 0;
            for (int pass = 0; pass < 2; ++pass)
            {
                std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditorAndMakeActive());
                pumpMs (250);
                edOk = edOk && ed != nullptr && ed->getWidth() > 0 && ed->getHeight() > 0;
                if (ed != nullptr)
                {
                    w = ed->getWidth();
                    h = ed->getHeight();
                }
                ed.reset();
                pumpMs (100);
            }
            check (edOk, "Editor opens, closes, and reopens cleanly (" + juce::String (w) + " x " + juce::String (h) + ")");
        }
        q.reset();
        p.reset();
        pumpMs (200);
    }

    return finishChecks();
}
