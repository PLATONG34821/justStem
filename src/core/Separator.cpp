#include "Separator.h"
#include "Fft.h"
#include "OrtRuntime.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <new>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace juststem
{
const char* backendName (Backend b)
{
    switch (b)
    {
    case Backend::CoreML:
        return "CoreML";
    case Backend::DirectML:
        return "DirectML";
    case Backend::CPU:
        return "CPU";
    }
    return "?";
}

namespace
{
bool isOutOfMemoryError (const std::string& msg)
{
    std::string lower = msg;
    for (char& c : lower)
        c = (char) std::tolower ((unsigned char) c);
    return lower.find ("allocate memory") != std::string::npos || lower.find ("out of memory") != std::string::npos ||
           lower.find ("not enough memory") != std::string::npos ||
           lower.find ("bad allocation") != std::string::npos || lower.find ("bad_alloc") != std::string::npos ||
           lower.find ("e_outofmemory") != std::string::npos;
}

struct BadOutput : std::runtime_error
{
    BadOutput() : std::runtime_error ("model produced invalid output on this backend") {}
};

bool hasFiniteSamples (const float* data, std::size_t n)
{
    for (std::size_t i = 0; i < n; ++i)
        if (!std::isfinite (data[i])) return false;
    return true;
}

bool hasEnergy (const float* data, std::size_t n)
{
    double energy = 0.0;
    for (std::size_t i = 0; i < n; i += 7)
        energy += (double) data[i] * data[i];
    return energy > 1e-12;
}

bool hasSignal (const std::vector<float>& planar)
{
    for (std::size_t i = 0; i < planar.size(); i += 13)
        if (std::fabs (planar[i]) > 1e-4f) return true;
    return false;
}

// GPU first, CPU as the fallback. Measured on an M4 (per 7.8 s chunk): CoreML 459 ms, CPU 925 ms.
#if defined(__APPLE__)
constexpr Backend backendOrder[]{ Backend::CoreML, Backend::CPU };
#elif defined(_WIN32)
constexpr Backend backendOrder[]{ Backend::DirectML, Backend::CPU };
#else
constexpr Backend backendOrder[]{ Backend::CPU };
#endif

/** The STFT the spectrogram models were trained with (torch.stft defaults): 2048-point, hop 512,
    periodic Hann window, centred with reflect padding, unnormalised. Bins are [channel][bin][frame]. */
class Stft
{
public:
    static constexpr int nfft = 2048, hop = 512, bins = nfft / 2 + 1, pad = nfft / 2;

    explicit Stft (int chunk)
        : chunk (chunk), frames (1 + chunk / hop), fft (nfft), window ((size_t) nfft), frame ((size_t) nfft),
          specRe ((size_t) nfft / 2), specIm ((size_t) nfft / 2), windowSum ((size_t) (chunk + nfft), 0.0f)
    {
        // Not dsp::hann: that rounds once in double, and its window (at most 1 float ulp away from this
        // one) moved the HQ selftest's SI-SDR by up to 0.8 dB. The fp16 model is that sensitive.
        for (int i = 0; i < nfft; ++i)
            window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * std::numbers::pi * i / nfft);
        for (int f = 0; f < frames; ++f)
            for (int i = 0; i < nfft; ++i)
                windowSum[(size_t) (f * hop + i)] += window[(size_t) i] * window[(size_t) i];
    }

    int numFrames() const { return frames; }
    std::size_t size() const { return (size_t) bins * (size_t) frames; } // per channel

    /** x[chunk] -> re/im[bins][frames] */
    void forward (const float* x, float* re, float* im)
    {
        for (int f = 0; f < frames; ++f)
        {
            for (int i = 0; i < nfft; ++i)
                frame[(size_t) i] = sample (x, f * hop + i - pad) * window[(size_t) i];
            fft.fft (frame.data(), specRe.data(), specIm.data());
            re[f] = specRe[0]; // DC
            im[f] = 0.0f;
            re[(size_t) (bins - 1) * (size_t) frames + (size_t) f] = specIm[0]; // Nyquist, packed into bin 0
            im[(size_t) (bins - 1) * (size_t) frames + (size_t) f] = 0.0f;
            for (int k = 1; k < bins - 1; ++k)
            {
                re[(size_t) k * (size_t) frames + (size_t) f] = specRe[(size_t) k];
                im[(size_t) k * (size_t) frames + (size_t) f] = specIm[(size_t) k];
            }
        }
    }

    /** re/im[bins][frames] -> y[chunk] (overwritten) */
    void inverse (const float* re, const float* im, float* y)
    {
        acc.assign ((size_t) (chunk + nfft), 0.0f);
        for (int f = 0; f < frames; ++f)
        {
            specRe[0] = re[f];
            specIm[0] = re[(size_t) (bins - 1) * (size_t) frames + (size_t) f];
            for (int k = 1; k < bins - 1; ++k)
            {
                specRe[(size_t) k] = re[(size_t) k * (size_t) frames + (size_t) f];
                specIm[(size_t) k] = im[(size_t) k * (size_t) frames + (size_t) f];
            }
            fft.ifft (specRe.data(), specIm.data(), frame.data());
            for (int i = 0; i < nfft; ++i)
                acc[(size_t) (f * hop + i)] += frame[(size_t) i] * window[(size_t) i];
        }
        for (int i = 0; i < chunk; ++i)
        {
            const auto j = (size_t) (i + pad);
            y[i] = acc[j] / ((float) nfft * std::max (windowSum[j], 1e-8f));
        }
    }

private:
    /** x with reflect padding at both ends (torch.stft center=True). */
    float sample (const float* x, int i) const
    {
        if (i < 0) i = -i;
        if (i >= chunk) i = 2 * (chunk - 1) - i;
        return x[i];
    }

    int chunk, frames;
    Pow2Fft fft;
    std::vector<float> window, frame;
    std::vector<float> specRe, specIm;
    std::vector<float> windowSum, acc;
};

/** A model loaded on a backend, with its buffers (hundreds of MB). */
class LoadedModel
{
public:
    LoadedModel (const ModelSpec& s, const std::string& path, Backend backend, const std::string& coremlCache)
        : spec (s), session (ort::openSession (path, backend, coremlCache))
    {
        if (spec.input == ModelInput::Spectrogram) stft = std::make_unique<Stft> (spec.chunkSamples);
    }

    /** planar [2][chunk] -> audio [stem][channel][chunk], valid until the next run() */
    const float* run (std::vector<float>& planar)
    {
        return spec.input == ModelInput::Spectrogram ? runSpectrogram (planar) : runWaveform (planar);
    }

private:
    const float* runWaveform (std::vector<float>& planar)
    {
        auto input = ort::tensor (planar, { 1, 2, spec.chunkSamples });
        const char* in[]{ "mix" };
        const char* out[]{ "stems" };
        output = session->Run (Ort::RunOptions{}, in, &input, 1, out, 1);
        if (output.empty()) throw std::runtime_error ("model returned no output tensor");
        return ort::floats (output[0], (std::size_t) numStems * 2 * (std::size_t) spec.chunkSamples, "stems");
    }

    const float* runSpectrogram (std::vector<float>& planar)
    {
        const auto chunk = (std::size_t) spec.chunkSamples;
        const auto per = stft->size(); // one channel's bins x frames
        re.resize (2 * per);
        im.resize (2 * per);
        for (std::size_t c = 0; c < 2; ++c)
            stft->forward (planar.data() + c * chunk, re.data() + c * per, im.data() + c * per);

        const std::vector<std::int64_t> shape{ 1, 2, Stft::bins, stft->numFrames() };
        Ort::Value inputs[]{ ort::tensor (re, shape), ort::tensor (im, shape) };
        const char* in[]{ "spec_real", "spec_imag" };
        const char* out[]{ "out_spec_real", "out_spec_imag" };
        const auto spectra = session->Run (Ort::RunOptions{}, in, inputs, 2, out, 2);
        if (spectra.size() < 2) throw std::runtime_error ("model returned incomplete spectrogram tensors");
        const float* outRe = ort::floats (spectra[0], 2 * (std::size_t) numStems * per, "out_spec_real");
        const float* outIm = ort::floats (spectra[1], 2 * (std::size_t) numStems * per, "out_spec_imag");

        audio.resize ((std::size_t) numStems * 2 * chunk);
        for (std::size_t sc = 0; sc < (std::size_t) numStems * 2; ++sc) // stem x channel, in tensor order
            stft->inverse (outRe + sc * per, outIm + sc * per, audio.data() + sc * chunk);
        return audio.data();
    }

    const ModelSpec& spec;
    std::unique_ptr<Ort::Session> session;
    std::vector<Ort::Value> output;   // runWaveform's result
    std::unique_ptr<Stft> stft;       // spectrogram models:
    std::vector<float> re, im, audio; // the mix's spectrum, and runSpectrogram's result
};

constexpr auto notEnoughMemory = "Not enough memory to split this song. Close other apps or try Fast mode.";
} // namespace

namespace model
{
const ModelSpec& forFile (std::string_view path)
{
    for (const auto* s : { &hq, &fast })
        if (path.size() >= s->fileName.size() && path.substr (path.size() - s->fileName.size()) == s->fileName)
            return *s;
    return fast;
}
} // namespace model

std::string Separator::coremlCacheFolder (const std::string& modelPath, const std::string& cacheDir)
{
    namespace fs = std::filesystem;
    const fs::path model (std::u8string (modelPath.begin(), modelPath.end()));
    const fs::path base (std::u8string (cacheDir.begin(), cacheDir.end()));
    std::error_code ec;
    const auto size = fs::file_size (model, ec);
    if (ec || size == 0) return {};
    // A fingerprint of the contents, not the modification time: the AU, VST3 and standalone each bundle
    // their own copy of the model, and those copies must share one compiled model. Hashing 32 spread-out
    // 64 KB blocks reads 2 MB, which takes milliseconds.
    std::uint64_t hash = 1469598103934665603ull; // FNV-1a
    if (std::ifstream in{ model, std::ios::binary }; in && size > 0)
    {
        std::vector<char> block (1 << 16);
        constexpr int blocks = 32;
        for (int i = 0; i < blocks; ++i)
        {
            const auto at =
                (std::uintmax_t) ((double) (size > block.size() ? size - block.size() : 0) * i / (blocks - 1));
            in.clear();
            in.seekg ((std::streamoff) at);
            in.read (block.data(), (std::streamsize) block.size());
            for (std::streamsize k = 0; k < in.gcount(); ++k)
                hash = (hash ^ (unsigned char) block[(size_t) k]) * 1099511628211ull;
        }
    }
    const auto stem = model.stem().u8string();
    char hex[17];
    std::snprintf (hex, sizeof hex, "%016llx", (unsigned long long) hash);
    const auto tag = "-" + std::to_string ((unsigned long long) size) + "-" + hex;
    const auto name = stem + std::u8string (tag.begin(), tag.end());

    // Older compiles of the same model (and the pre-versioned folder named just after it).
    for (const auto& entry : fs::directory_iterator (base, ec))
    {
        const auto other = entry.path().filename().u8string();
        if (other != name && (other == stem || other.starts_with (stem + u8"-"))) fs::remove_all (entry.path(), ec);
    }
    const auto folder = base / name;
    fs::create_directories (folder, ec);
    const auto u8 = folder.u8string();
    return { u8.begin(), u8.end() };
}

Separator::Separator (std::string path, [[maybe_unused]] const std::string& cacheDir)
    : modelPath (std::move (path)), spec (model::forFile (modelPath))
{
#if defined(__APPLE__) // only CoreML compiles and caches models
    if (!cacheDir.empty()) modelCache = coremlCacheFolder (modelPath, cacheDir);
#endif
}

StemMap Separator::separate (const StereoAudio& mix, const std::function<void (const SeparationProgress&)>& onProgress,
                             const std::atomic<bool>& cancel)
{
    const int N = (int) mix.size();
    const int chunk = spec.chunkSamples;
    const int ov = (int) std::floor ((float) chunk * overlap);
    const int step = chunk - ov;
    const int total = std::max (1, (int) std::ceil ((double) (N - ov) / step));

    // HT-Demucs expects the mix normalised by its standard deviation (see demucs/separate.py).
    double sum = 0, sumSq = 0;
    for (int i = 0; i < N; ++i)
    {
        const double m = 0.5 * (mix.left[(size_t) i] + mix.right[(size_t) i]);
        sum += m;
        sumSq += m * m;
    }
    const double mean = sum / std::max (1, N);
    const double var = sumSq / std::max (1, N) - mean * mean;
    const float inputScale =
        spec.normaliseInput && std::isfinite (var) ? (float) (1.0 / std::sqrt (var > 1e-12 ? var : 1e-12)) : 1.0f;
    const float outScale = 1.0f / inputScale;

    std::vector<float> fadeIn ((size_t) ov);
    for (int i = 0; i < ov; ++i)
        fadeIn[(size_t) i] = (float) i / (float) ov;

    for (auto backend : backendOrder)
    {
        const bool last = backend == backendOrder[std::size (backendOrder) - 1];
        try
        {
            currentBackend = backend;
            LoadedModel loaded (spec, modelPath, backend, modelCache); // freed however this attempt ends

            std::vector<StereoAudio> out ((size_t) numStems);
            for (auto& s : out)
            {
                s.left.assign ((size_t) N, 0.0f);
                s.right.assign ((size_t) N, 0.0f);
            }

            bool checked = false;
            std::vector<float> planar ((size_t) chunk * 2, 0.0f);
            const std::size_t outCount = (std::size_t) numStems * 2 * (std::size_t) chunk;
            const auto t0 = std::chrono::steady_clock::now();
            for (int seg = 0; seg < total; ++seg)
            {
                if (cancel.load()) throw std::runtime_error ("cancelled");
                const int start = seg * step;
                const int len = std::min (chunk, N - start);
                for (int i = 0; i < len; ++i)
                {
                    planar[(size_t) i] = mix.left[(size_t) (start + i)] * inputScale;
                    planar[(size_t) (chunk + i)] = mix.right[(size_t) (start + i)] * inputScale;
                }
                if (len < chunk)
                {
                    std::fill (planar.begin() + len, planar.begin() + chunk, 0.0f);
                    std::fill (planar.begin() + chunk + len, planar.end(), 0.0f);
                }
                const float* audio = loaded.run (planar);
                if (!hasFiniteSamples (audio, outCount)) throw BadOutput();
                if (!checked && hasSignal (planar))
                {
                    if (!hasEnergy (audio, outCount)) throw BadOutput();
                    checked = true;
                }

                for (int s = 0; s < numStems; ++s)
                {
                    auto& dst = out[(size_t) s];
                    const float* l = audio + (size_t) s * 2 * (size_t) chunk;
                    const float* r = l + chunk;
                    for (int i = 0; i < len; ++i)
                    {
                        float w = outScale;
                        if (seg > 0 && i < ov)
                            w *= fadeIn[(size_t) i];
                        else if (seg < total - 1 && i >= step)
                            w *= 1.0f - fadeIn[(size_t) (i - step)];
                        dst.left[(size_t) (start + i)] += l[i] * w;
                        dst.right[(size_t) (start + i)] += r[i] * w;
                    }
                }

                const double elapsed = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
                if (onProgress) onProgress ({ seg + 1, total, elapsed / (seg + 1) * (total - seg - 1), backend });
            }

            StemMap result;
            for (int s = 0; s < numStems; ++s)
                result[spec.outputStems[(size_t) s]] = std::move (out[(size_t) s]);
            return result;
        }
        catch (const std::bad_alloc&)
        {
            throw std::runtime_error (notEnoughMemory);
        }
        catch (const Ort::Exception& e) // the GPU failed: on to the next backend
        {
            if (cancel.load()) throw std::runtime_error ("cancelled");
            if (ort::isMemoryCritical() || (last && isOutOfMemoryError (e.what())))
                throw std::runtime_error (notEnoughMemory);
            if (last) throw std::runtime_error (std::string ("ONNX Runtime: ") + e.what());
        }
        catch (const std::runtime_error&) // BadOutput too
        {
            if (cancel.load()) throw std::runtime_error ("cancelled");
            if (last) throw;
        }
    }
    throw std::runtime_error ("no backend available");
}

float fitUnderFullScale (StemMap& stems)
{
    const float ceiling = std::pow (10.0f, -0.1f / 20.0f);
    std::vector<StereoAudio*> all;
    const StereoAudio* vocals = nullptr;
    std::size_t n = 0;
    for (auto& [stem, audio] : stems)
    {
        all.push_back (&audio);
        if (stem == Stem::Vocals) vocals = &audio;
        n = std::max (n, audio.size());
    }
    for (auto* a : all)
        for (auto* x : { &a->left, &a->right })
            for (auto& v : *x)
                if (!std::isfinite (v)) v = 0.0f;
    float peak = 0;
    for (int ch = 0; ch < 2; ++ch)
        for (std::size_t i = 0; i < n; ++i)
        {
            float sum = 0, voice = 0;
            for (const auto* a : all)
            {
                const auto& x = ch == 0 ? a->left : a->right;
                if (i >= x.size()) continue;
                sum += x[i];
                peak = std::max (peak, std::abs (x[i]));
                if (a == vocals) voice = x[i];
            }
            peak = std::max ({ peak, std::abs (sum), std::abs (sum - voice) });
        }
    if (peak <= ceiling) return 0.0f;
    const float gain = ceiling / peak;
    for (auto* a : all)
        for (auto* x : { &a->left, &a->right })
            for (auto& v : *x)
                v *= gain;
    return 20.0f * std::log10 (gain);
}
} // namespace juststem
