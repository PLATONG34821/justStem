#include "StemPlayer.h"

#include <limits>

namespace juststem
{
namespace
{
/** Adds a stereo pair into `buffer` from `start`; a mono host gets the average of the two. */
void addStereo (juce::AudioBuffer<float>& buffer, int start, const float* left, const float* right, int numSamples)
{
    const int channels = buffer.getNumChannels();
    if (channels == 0) return;
    const float gain = channels == 1 ? 0.5f : 1.0f;
    buffer.addFrom (0, start, left, numSamples, gain);
    buffer.addFrom (channels == 1 ? 0 : 1, start, right, numSamples, gain);
}
} // namespace

// ============================================================================ Bus
void StemPlayer::Bus::prepare (int mixSize, int maxBlock)
{
    mixL.assign ((size_t) mixSize, 0.0f);
    mixR.assign ((size_t) mixSize, 0.0f);
    out.setSize (2, maxBlock);
}

int StemPlayer::Bus::resample (double ratio, int numSamples)
{
    interpR.process (ratio, mixR.data(), out.getWritePointer (1), numSamples);
    return interpL.process (ratio, mixL.data(), out.getWritePointer (0), numSamples);
}

void StemPlayer::Bus::reset()
{
    interpL.reset();
    interpR.reset();
}

// ============================================================================ StemPlayer
void StemPlayer::prepare (double rate, int maxBlock)
{
    const juce::SpinLock::ScopedLockType sl (songLock);
    preparedBlock = 0;
    if (!std::isfinite (rate) || rate < 8000.0 || rate > 384000.0 || maxBlock <= 0) return;
    // Cap scratch allocations for hosts that announce huge offline block sizes (process() slices larger blocks).
    maxBlock = std::min (maxBlock, 65536);
    hostRate = rate;
    const int need = (int) std::ceil (maxBlock * sampleRate / rate) + 16;
    for (auto* bus : { &main, &drums, &vocals })
        bus->prepare (need, maxBlock);
    shifted.setSize (2, maxBlock);
    vocalsShifted.setSize (2, maxBlock);
    const int maxFade = std::max (1, (int) std::ceil (rate * 0.004));
    fadeL.assign ((size_t) maxFade, 0.0f);
    fadeR.assign ((size_t) maxFade, 0.0f);
    fadePos = fadeLen = 0;
    shifter.prepare (2, rate, maxBlock, true);
    vocalShifter.prepare (2, rate, maxBlock, true);
    vocalShifter.setPreserveFormants (true);
    // Both shifters use the same preset, so the same latency; the drums wait as long as the longer one.
    const int delay = std::max (0, std::max (shifter.latency(), vocalShifter.latency()));
    drumDelayL.assign ((size_t) delay, 0.0f);
    drumDelayR.assign ((size_t) delay, 0.0f);
    drumDelayPos = 0;
    // The shifters start over, so playback stops reading ahead and re-primes at the current position.
    moveTo (std::max<juce::int64> (0, position - readAhead));
    shiftedBy = 0;
    preparedBlock = maxBlock;
}

void StemPlayer::setSong (SongResultPtr s)
{
    // Playback stops at the end of the shortest stem, so no stem is ever read past its end (a song
    // missing a stem doesn't play at all).
    juce::int64 newLength = s != nullptr ? std::numeric_limits<juce::int64>::max() : 0;
    if (s != nullptr)
        for (auto stem : stemOrder)
        {
            const auto it = s->stems.find (stem);
            newLength = std::min<juce::int64> (newLength, it != s->stems.end() ? (juce::int64) it->second.size() : 0);
        }
    {
        // The song, its length and the position change together: the audio thread reads them under this lock.
        const juce::SpinLock::ScopedLockType sl (songLock);
        std::swap (song, s);
        length = newLength;
        moveTo (0);
        playing = false;
        fadePos = fadeLen = 0;
    }
    // `s` now holds the previous song; it's freed here on the message thread, not the audio thread.
}

float StemPlayer::targetGain (int i) const
{
    bool anySolo = false;
    for (auto& s : solo)
        anySolo |= s.load();
    if (mute[(size_t) i] || (anySolo && !solo[(size_t) i])) return 0.0f;
    return volume[(size_t) i];
}

void StemPlayer::snapGains()
{
    for (int i = 0; i < numStems; ++i)
        currentGain[(size_t) i] = targetGain (i);
}

void StemPlayer::moveTo (juce::int64 pos)
{
    position = pos;
    readAhead = 0;
    primed = false;
    for (auto* bus : { &main, &drums, &vocals })
        bus->reset();
}

void StemPlayer::fillResampled (int numOut, bool split)
{
    const juce::int64 len = length, pos = position;
    const double ratio = sampleRate / hostRate;
    const int need = std::min ((int) std::ceil (numOut * ratio) + 8, (int) main.mixL.size());
    for (auto* bus : { &main, &drums, &vocals })
        if (split || bus == &main)
        {
            std::fill_n (bus->mixL.begin(), need, 0.0f);
            std::fill_n (bus->mixR.begin(), need, 0.0f);
        }
    const int avail = (int) std::clamp<juce::int64> (len - pos, 0, need);
    // ~5 ms per unit gain change at 44.1 kHz, independent of the host's block or sub-block size.
    constexpr float maxGainStep = 1.0f / (0.005f * (float) sampleRate);
    if (avail > 0)
    {
        for (int i = 0; i < numStems; ++i)
        {
            const float g0 = currentGain[(size_t) i], g1 = targetGain (i);
            if (juce::exactlyEqual (g0, 0.0f) && juce::exactlyEqual (g1, 0.0f)) continue;
            const auto stem = stemOrder[(size_t) i];
            auto& bus = split && stem == Stem::Drums ? drums : split && stem == Stem::Vocals ? vocals : main;
            float* dstL = bus.mixL.data();
            float* dstR = bus.mixR.data();
            const auto& st = song->stems.at (stem);
            const float* l = st.left.data() + pos;
            const float* r = st.right.data() + pos;
            if (juce::exactlyEqual (g0, g1))
            {
                for (int k = 0; k < avail; ++k)
                {
                    dstL[k] += l[k] * g0;
                    dstR[k] += r[k] * g0;
                }
            }
            else
            {
                const float step = g1 > g0 ? maxGainStep : -maxGainStep;
                float g = g0;
                for (int k = 0; k < avail; ++k)
                {
                    g = step > 0.0f ? std::min (g + step, g1) : std::max (g + step, g1);
                    dstL[k] += l[k] * g;
                    dstR[k] += r[k] * g;
                }
                currentGain[(size_t) i] = g;
            }
        }
    }
    else
        snapGains();
    if (split)
    {
        drums.resample (ratio, numOut);
        vocals.resample (ratio, numOut);
    }
    position = pos + main.resample (ratio, numOut);
}

void StemPlayer::shiftBuses (int numOut)
{
    shifter.process (main.out.getArrayOfReadPointers(), shifted.getArrayOfWritePointers(), numOut);
    vocalShifter.process (vocals.out.getArrayOfReadPointers(), vocalsShifted.getArrayOfWritePointers(), numOut);
}

void StemPlayer::pushDrumDelay (int numOut, bool addToMain)
{
    const int delayLen = (int) drumDelayL.size();
    const float* dL = drums.out.getReadPointer (0);
    const float* dR = drums.out.getReadPointer (1);
    if (delayLen <= 0)
    {
        if (addToMain) addStereo (main.out, 0, dL, dR, numOut);
        return;
    }
    float* outL = main.out.getWritePointer (0);
    float* outR = main.out.getWritePointer (1);
    for (int k = 0; k < numOut; ++k)
    {
        const float delayedL = drumDelayL[(size_t) drumDelayPos];
        const float delayedR = drumDelayR[(size_t) drumDelayPos];
        drumDelayL[(size_t) drumDelayPos] = dL[k];
        drumDelayR[(size_t) drumDelayPos] = dR[k];
        if (++drumDelayPos == delayLen) drumDelayPos = 0;
        if (addToMain)
        {
            outL[k] += delayedL;
            outR[k] += delayedR;
        }
    }
}

void StemPlayer::renderBlock (int numOut)
{
    const bool shift = shiftedBy != 0;
    fillResampled (numOut, shift);
    if (!shift) return;
    shiftBuses (numOut);
    for (int c = 0; c < 2; ++c)
    {
        main.out.copyFrom (c, 0, shifted, c, 0, numOut);
        main.out.addFrom (c, 0, vocalsShifted, c, 0, numOut);
    }
    pushDrumDelay (numOut, true);
}

void StemPlayer::captureFade()
{
    const int total = (int) fadeL.size();
    if (total <= 0) return;
    // Preserve any in-progress fade tail before overwriting fadeL/fadeR.
    const int prevRem = std::max (0, fadeLen - fadePos);
    const int prevLen = std::max (1, fadeLen);
    if (prevRem > 0 && fadePos > 0)
    {
        std::move (fadeL.begin() + fadePos, fadeL.begin() + fadeLen, fadeL.begin());
        std::move (fadeR.begin() + fadePos, fadeR.begin() + fadeLen, fadeR.begin());
    }
    const juce::int64 endPos = length.load() + readAhead.load();
    int written = 0;
    while (written < total && position.load() < endPos)
    {
        const int step = std::min (total - written, preparedBlock);
        renderBlock (step);
        const float* l = main.out.getReadPointer (0);
        const float* r = main.out.getReadPointer (1);
        for (int i = 0; i < step; ++i)
        {
            const int idx = written + i;
            float sl = l[i], sr = r[i];
            if (idx < prevRem)
            {
                const float pw = (float) (fadePos + idx + 1) / (float) prevLen;
                sl = fadeL[(size_t) idx] + sl * pw;
                sr = fadeR[(size_t) idx] + sr * pw;
            }
            const float decay = 1.0f - (float) (idx + 1) / (float) total;
            fadeL[(size_t) idx] = sl * decay;
            fadeR[(size_t) idx] = sr * decay;
        }
        written += step;
    }
    for (int i = written; i < total; ++i)
    {
        const float decay = 1.0f - (float) (i + 1) / (float) total;
        fadeL[(size_t) i] = i < prevRem ? fadeL[(size_t) i] * decay : 0.0f;
        fadeR[(size_t) i] = i < prevRem ? fadeR[(size_t) i] * decay : 0.0f;
    }
    fadePos = 0;
    fadeLen = total;
}

void StemPlayer::primeShifters (juce::int64 targetPos)
{
    targetPos = juce::jlimit<juce::int64> (0, length.load(), targetPos);
    snapGains();
    moveTo (targetPos);
    shifter.reset();
    vocalShifter.reset();
    std::fill (drumDelayL.begin(), drumDelayL.end(), 0.0f);
    std::fill (drumDelayR.begin(), drumDelayR.end(), 0.0f);
    drumDelayPos = 0;
    for (int left = shifter.latency(); left > 0;)
    {
        const int step = std::min (left, preparedBlock);
        fillResampled (step, true);
        shiftBuses (step);
        pushDrumDelay (step, false);
        left -= step;
    }
    readAhead = position.load() - targetPos;
    primed = true;
}

void StemPlayer::process (juce::AudioBuffer<float>& buffer, double hostSeconds)
{
    const juce::SpinLock::ScopedTryLockType sl (songLock);
    if (!sl.isLocked() || song == nullptr || preparedBlock <= 0) return;

    const bool follow = followHost.load (std::memory_order_relaxed);
    const juce::int64 len = length;
    const bool active = follow ? (hostSeconds >= 0) : playing.load();
    juce::int64 audible = std::clamp<juce::int64> (position.load() - readAhead.load(), 0, len);
    const int t = transpose;
    const double s = seekRequest.exchange (-1);
    const bool hostJump = follow && active &&
                          ((t != 0 && (shiftedBy == 0 || !primed)) ||
                           std::abs ((juce::int64) (hostSeconds * sampleRate) - audible) > 2048);
    const bool stopping = !active && wasActive;
    const bool jumping =
        active && wasActive && (s >= 0 || hostJump || (t == 0 && shiftedBy != 0) || (t != 0 && shiftedBy == 0));
    if ((stopping || jumping) && (shiftedBy == 0 || primed))
        captureFade();
    else if (active && !wasActive)
    {
        snapGains();
        if (fadePos < fadeLen)
        {
            std::move (fadeL.begin() + fadePos, fadeL.begin() + fadeLen, fadeL.begin());
            std::move (fadeR.begin() + fadePos, fadeR.begin() + fadeLen, fadeR.begin());
            fadeLen -= fadePos;
            fadePos = 0;
        }
        else
        {
            std::fill (fadeL.begin(), fadeL.end(), 0.0f);
            std::fill (fadeR.begin(), fadeR.end(), 0.0f);
            fadePos = 0;
            fadeLen = (int) fadeL.size();
        }
    }

    bool needPrime = false;

    // Transpose: a shifter delays its output by latency(), so starting or seeking feeds that many
    // samples from `audible` through it first and renders silence-padded tails at the end so the
    // first and last ~120 ms are never dropped.
    if (t != shiftedBy)
    {
        if (t == 0)
            moveTo (audible);
        else
        {
            shifter.setSemitones ((float) t);
            vocalShifter.setSemitones ((float) t);
            if (shiftedBy == 0) needPrime = true;
        }
        shiftedBy = t;
    }

    // Follow the DAW: play while the host plays, at the host's position.
    if (follow && active)
    {
        const auto want = (juce::int64) (hostSeconds * sampleRate);
        if ((shiftedBy != 0 && !primed) || std::abs (want - audible) > 2048)
        {
            audible = std::max<juce::int64> (0, want);
            if (shiftedBy != 0 && audible < len)
                needPrime = true;
            else
            {
                moveTo (audible);
                primed = shiftedBy != 0; // past the end: nothing to feed the shifters
            }
        }
    }
    if (s >= 0)
    {
        audible = juce::jlimit<juce::int64> (0, len, (juce::int64) (s * sampleRate));
        if (shiftedBy != 0 && active)
            needPrime = true;
        else
            moveTo (audible);
    }
    if (active && !wasActive && shiftedBy != 0 && !primed) needPrime = true;
    if (!active && wasActive) moveTo (audible);
    wasActive = active;
    if (!active)
    {
        if (fadePos < fadeLen)
        {
            const int n = std::min (buffer.getNumSamples(), fadeLen - fadePos);
            addStereo (buffer, 0, fadeL.data() + fadePos, fadeR.data() + fadePos, n);
            fadePos += n;
        }
        return;
    }

    if (needPrime && shiftedBy != 0) primeShifters (audible);

    // Hosts may send more samples than prepareToPlay announced: render in pieces of the prepared
    // size, so the scratch buffers are never overrun or reallocated here.
    const int numOut = buffer.getNumSamples();
    for (int done = 0; done < numOut; done += preparedBlock)
        if (!render (buffer, done, std::min (preparedBlock, numOut - done), follow)) break;
}

bool StemPlayer::render (juce::AudioBuffer<float>& buffer, int start, int numOut, bool follow)
{
    const juce::int64 len = length, endPos = len + readAhead.load();
    if (position.load() < endPos)
    {
        renderBlock (numOut);
        float* l = main.out.getWritePointer (0);
        float* r = main.out.getWritePointer (1);
        if (fadePos < fadeLen)
        {
            const int n = std::min (numOut, fadeLen - fadePos);
            for (int i = 0; i < n; ++i)
            {
                const float w = (float) (fadePos + i + 1) / (float) fadeLen;
                l[i] = fadeL[(size_t) (fadePos + i)] + l[i] * w;
                r[i] = fadeR[(size_t) (fadePos + i)] + r[i] * w;
            }
            fadePos += n;
        }
        addStereo (buffer, start, l, r, numOut);
    }
    if (position.load() < endPos) return true;
    if (!follow)
    {
        playing = false;
        moveTo (len);
    }
    return false;
}
} // namespace juststem
