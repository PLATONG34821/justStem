#pragma once

#include "AppPaths.h"

#include <atomic>

namespace juststem
{
/** What justStem downloads on first use: the command-line tools YouTube import needs, into paths::tools(), and
    the AI models. Blocking (call from a background thread); throw std::runtime_error, "cancelled" when
    `cancel` is set. The tools are checked against the SHA-256 published with the official release. */

/** yt-dlp (the official build for this OS). Lets yt-dlp update itself at most once a day. */
juce::File ensureYtDlp (const ProgressCallback&, const std::atomic<bool>& cancel);

/** Deno, the JavaScript runtime yt-dlp needs for YouTube. Refreshed monthly. */
juce::File ensureDeno (const ProgressCallback&, const std::atomic<bool>& cancel);

/** A model file (separation, or MIDI): downloaded into `dest` from justStem's GitHub model releases if
    missing, and checked against the SHA-256 in this build. */
juce::File ensureModel (const juce::File& dest, const ProgressCallback&, const std::atomic<bool>& cancel);

/** Like ensureModel, for a model that is a folder (a Core ML .mlpackage): downloaded as "<name>.zip", then
    unpacked into `dest`. */
juce::File ensureModelFolder (const juce::File& dest, const ProgressCallback&, const std::atomic<bool>& cancel);

/** Extract a 64-hex SHA-256 digest for `fileName` from a checksum file (single-line or multi-line),
    or empty when missing or malformed (e.g. an HTTP error page). */
juce::String findSha256InSums (const juce::String& sumsText, const juce::String& fileName);

/** Extract `zipFile` safely into `destDir`, rejecting symlinks, path traversal, and oversized archives.
    If `singleEntryName` is non-empty, only extracts that exact entry. */
void extractZipSafe (const juce::File& zipFile, const juce::File& destDir,
                     const juce::String& singleEntryName = {}, juce::int64 maxUncompressedBytes = 512LL * 1024 * 1024,
                     int maxEntries = 2048);
} // namespace juststem
