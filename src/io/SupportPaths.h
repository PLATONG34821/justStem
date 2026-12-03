// Shared by the just plug-ins: edit justAudio/shared/src/io/SupportPaths.h, then run python3 shared/sync.py.
#pragma once

#include <juce_core/juce_core.h>

namespace juststem
{
/** Keeps the plug-in's shared library mapped in the host process when a detached/abandoned background
    task outlives the last processor instance, so dlclose / FreeLibrary can't unmap code still running. */
void pinPluginBinary() noexcept;

/** Where justStem keeps its files. */
namespace paths
{
/** JUSTSTEM_DATA_DIR (for tests and screenshots): keep everything in that folder instead, so a run
        doesn't touch the user's files or caches. Empty in normal use. */
inline juce::File dataOverride()
{
    const auto v = juce::SystemStats::getEnvironmentVariable ("JUSTSTEM_DATA_DIR", {});
    return v.isNotEmpty() && juce::File::isAbsolutePath (v) ? juce::File (v) : juce::File();
}

/** User presets retain their shipped location, or use <JUSTSTEM_DATA_DIR>/presets for isolated runs. */
inline juce::File presets()
{
    if (const auto o = dataOverride(); o != juce::File()) return o.getChildFile ("presets");
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Audio/Presets/justStem");
}

/** The app's data folder, created on demand:
          macOS    ~/Library/Application Support/justStem
          Windows  %APPDATA%\justStem
          Linux    ~/.config/justStem
        or <JUSTSTEM_DATA_DIR>/support. */
inline juce::File supportRoot()
{
    if (const auto o = dataOverride(); o != juce::File())
    {
        const auto dir = o.getChildFile ("support");
        dir.createDirectory();
        return dir;
    }
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#if JUCE_MAC
    dir = dir.getChildFile ("Application Support");
#endif
    dir = dir.getChildFile ("justStem");
    dir.createDirectory();
    return dir;
}

/** A sub-folder of supportRoot(), created on demand. */
inline juce::File support (const char* name)
{
    auto dir = supportRoot().getChildFile (name);
    dir.createDirectory();
    return dir;
}
} // namespace paths
} // namespace juststem
