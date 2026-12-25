#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace juststem
{
/** Decoded audio at its original sample rate. */
struct DecodedAudio
{
    std::vector<float> left, right;
    double sampleRate = 0;
};

/** True if the file is an MP4 / M4A container (checks for the 'ftyp' box, not the extension). */
bool isMp4File (const juce::File&);

/** Decode the AAC track of an MP4 / M4A file: classic files (iTunes, most encoders) and
    fragmented ones (YouTube). Uses FFmpeg on every OS.
    Mono is copied to both channels; more than two channels are downmixed.
    Throws std::runtime_error ("Couldn't read "<file name>": <why>"), also (songTooLong) for audio longer
    than `maxSeconds`, checked against the track duration and decoded sample count. */
DecodedAudio decodeM4a (const juce::File&, double maxSeconds);
/** Decode an MP3 (or refuse anything that isn't one), as decodeM4a does, with FFmpeg's gapless trimming. */
DecodedAudio decodeMp3 (const juce::File&, double maxSeconds);
} // namespace juststem
