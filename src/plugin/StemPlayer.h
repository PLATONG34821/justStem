#pragma once

#include "../core/PitchShift.h"
#include "SongResult.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cmath>
#include <functional>

namespace juststem
{
/** Real-time preview of the stems, mixed into the plug-in's output.
    Index 0..5 = stemOrder (vocals, drums, bass, guitar, piano, other). */
class StemPlayer
{
public:
    StemPlayer()
    {
        for (auto& v : volume)
            v = 1.0f;
        for (auto& m : mute)
            m = false;
        for (auto& s : solo)
            s = false;
    }

    /** Message thread, before playback (prepareToPlay). */
    void prepare (double hostSampleRate, int maxBlock);

    /** Message thread. Pass nullptr to clear. */
    void setSong (SongResultPtr song);

    /** Audio thread: adds the preview to `buffer`. hostSeconds < 0 when the host isn't playing. */
    void process (juce::AudioBuffer<float>& buffer, double hostSeconds);

    /** Called when a user-facing setting (mute, solo, volume, Follow DAW) changes. */
    std::function<void()> onSettingChanged;

    // ---- controls (any thread)
    void setPlaying (bool p) { playing = p; }
    bool isPlaying() const { return playing; }
    void setFollowHost (bool f)
    {
        if (followHost.exchange (f) != f && onSettingChanged) onSettingChanged();
    }
    bool followsHost() const { return followHost; }
    void seek (double seconds)
    {
        if (std::isfinite (seconds)) seekRequest = std::clamp (seconds, 0.0, 1e9);
    }
    /** Where the listener is: playback reads ahead of this by the pitch shifter's delay. */
    double positionSeconds() const
    {
        return (double) std::clamp<juce::int64> (position.load() - readAhead.load(), 0, length.load()) / sampleRate;
    }
    /** Pitch-shift the pitched stems in the preview (semitones, 0 = off; drums stay unshifted).
        The tempo doesn't change. */
    void setTranspose (int semitones) { transpose = semitones; }
    double durationSeconds() const { return (double) length.load() / sampleRate; }

    static constexpr float maxVolume = 1.5f;

    void setVolume (int stem, float v)
    {
        v = std::isfinite (v) ? juce::jlimit (0.0f, maxVolume, v) : 1.0f;
        if (!juce::exactlyEqual (volume[(size_t) stem].exchange (v), v) && onSettingChanged) onSettingChanged();
    }
    void setMute (int stem, bool m)
    {
        if (mute[(size_t) stem].exchange (m) != m && onSettingChanged) onSettingChanged();
    }
    void setSolo (int stem, bool s)
    {
        if (solo[(size_t) stem].exchange (s) != s && onSettingChanged) onSettingChanged();
    }
    float getVolume (int stem) const { return volume[(size_t) stem]; }
    bool getMute (int stem) const { return mute[(size_t) stem]; }
    bool getSolo (int stem) const { return solo[(size_t) stem]; }

private:
    /** Stems mixed together at 44.1 kHz and resampled to hostRate. */
    struct Bus
    {
        std::vector<float> mixL, mixR; // 44.1 kHz scratch
        juce::LagrangeInterpolator interpL, interpR;
        juce::AudioBuffer<float> out;

        void prepare (int mixSize, int maxBlock);
        /** Mixes `numSamples` into `out`; returns how many 44.1 kHz samples that used up. */
        int resample (double ratio, int numSamples);
        void reset();
    };

    float targetGain (int stem) const;
    /** Audio thread: the gains jump to where they're heading (nothing is heard yet, so nothing clicks). */
    void snapGains();
    /** Audio thread: the next sample read is `pos`, with nothing left over from before. */
    void moveTo (juce::int64 pos);
    /** Audio thread: mixes and resamples `numSamples` (<= preparedBlock) into `main`. When `split` is true
        the vocals go to `vocals` (their own shifter, keeping formants) and the drums to `drums` (no
        shifter at all), and `main` holds the other stems. */
    void fillResampled (int numSamples, bool split);
    /** Audio thread: `main` and `vocals` through their pitch shifters, into `shifted` and `vocalsShifted`. */
    void shiftBuses (int numSamples);
    /** Audio thread: pushes `drums` through the shifter-matched delay line, adding the delayed
        drums onto `main` when `addToMain` is true. */
    void pushDrumDelay (int numSamples, bool addToMain);
    /** Audio thread: renders `numSamples` (<= preparedBlock) at hostRate into `main.out`, including pitch shift. */
    void renderBlock (int numSamples);
    /** Audio thread: captures a ~4 ms fade-out from the current stream so stops and seeks don't click. */
    void captureFade();
    /** Audio thread: fills the pitch shifters' pipeline from `targetPos` so playback starts there with no gap. */
    void primeShifters (juce::int64 targetPos);
    /** Audio thread: mixes, resamples and shifts `numSamples` (<= preparedBlock) into `buffer` at
        `start`. False once the song has ended. */
    bool render (juce::AudioBuffer<float>& buffer, int start, int numSamples, bool follow);

    juce::SpinLock songLock;
    SongResultPtr song; // guarded by songLock; only ever released on the message thread

    double hostRate = 44100;
    int preparedBlock = 0; // maxBlock from prepare(); 0 before it
    std::atomic<bool> playing{ false }, followHost{ false };
    std::atomic<double> seekRequest{ -1 };
    std::atomic<juce::int64> position{ 0 }, length{ 0 };
    std::atomic<juce::int64> readAhead{ 0 }; // 44.1 kHz samples; the shifters' delay while they're on
    std::atomic<int> transpose{ 0 };
    PitchShifter shifter, vocalShifter; // the same preset, so the same latency; vocalShifter keeps formants
    int shiftedBy = 0;                  // audio thread: the transpose the shifters are set to
    bool wasActive = false, primed = false;
    std::array<std::atomic<float>, numStems> volume;
    std::array<std::atomic<bool>, numStems> mute, solo;
    std::array<float, numStems> currentGain{};

    Bus main, drums, vocals; // every stem in `main`, unless transposed (see fillResampled)
    juce::AudioBuffer<float> shifted, vocalsShifted;
    std::vector<float> drumDelayL, drumDelayR; // hostRate circular delay matching the shifters' latency
    int drumDelayPos = 0;
    std::vector<float> fadeL, fadeR; // ~4 ms de-click tail at hostRate
    int fadePos = 0, fadeLen = 0;
};
} // namespace juststem
