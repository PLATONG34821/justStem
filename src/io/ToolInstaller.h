#pragma once

#include "AppPaths.h"

#include <atomic>

namespace juststem
{
/** The command-line tools YouTube import needs, downloaded on first use into paths::tools().
    Each download is checked against the SHA-256 published with the official release.
    Both are blocking (call from a background thread) and throw std::runtime_error. */

/** yt-dlp (the official build for this OS). Lets yt-dlp update itself at most once a day. */
juce::File ensureYtDlp (const ProgressCallback&, const std::atomic<bool>& cancel);

/** Deno, the JavaScript runtime yt-dlp needs for YouTube. Refreshed monthly. */
juce::File ensureDeno (const ProgressCallback&, const std::atomic<bool>& cancel);

/** Download a model file (separation, or MIDI) into `dest` from justStem's GitHub model release
    if missing, verifying its SHA-256 against SHA256SUMS. */
juce::File ensureModel (const juce::File& dest, const ProgressCallback&, const std::atomic<bool>& cancel);

/** A model that is a folder (a Core ML .mlpackage): downloaded as "<name>.zip" by ensureModel, then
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
