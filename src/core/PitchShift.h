#pragma once

#include "Audio.h"

#include <functional>
#include <memory>

namespace juststem
{
/** Real-time pitch shifting without changing the tempo (Signalsmith Stretch). The output is
    delayed by latency() samples. */
class PitchShifter
{
public:
    PitchShifter();
    ~PitchShifter();

    /** Allocates; call before processing (not on the audio thread). */
    void prepare (int channels, double rate, int maxBlock, bool splitComputation = false);
    // Real-time safe from here on.
    void setSemitones (float semitones);
    /** Keeps the timbre (the spectral envelope, so a voice keeps its size) while the pitch moves. Meant for
        a single voice: on chords or a full mix the envelope estimate wobbles. */
    void setPreserveFormants (bool preserve);
    int latency() const { return delay; }
    void reset();
    void process (const float* const* in, float* const* out, int numSamples);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    int delay = 0;
};

/** Offline: the whole song shifted, aligned with the original (no delay).
    `preserveFormants` as in PitchShifter::setPreserveFormants.
    `progress` gets 0..1 and returns false to cancel (the result is then empty). */
StereoAudio pitchShift (const StereoAudio&, float semitones, int rate,
                        const std::function<bool (double)>& progress = {}, bool preserveFormants = false);
} // namespace juststem
