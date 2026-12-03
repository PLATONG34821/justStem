#include "Transcriber.h"

#if defined(__APPLE__)
#include "CoreMLNet.h"
#endif

#include <onnxruntime_cxx_api.h>

#include <signalsmith-linear/fft.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <numeric>
#include <stdexcept>

namespace juststem
{
Ort::Env& ortEnv(); // Separator.cpp: one ONNX Runtime environment for every model
void configureOrtSession (Ort::SessionOptions& so, bool cpuSession);
void appendDirectML (Ort::SessionOptions& so);

namespace
{
void checkCancel (const std::atomic<bool>& cancel)
{
    if (cancel.load()) throw std::runtime_error ("cancelled");
}

// The GPU first, the CPU as the fallback, like the stem models. On macOS, Core ML runs its own
// conversion of the model (model::midiCoreMLFile), not the ONNX file: ONNX Runtime's CoreML provider
// runs Transkun barely faster than the CPU.
#if defined(_WIN32)
constexpr Backend midiBackends[]{ Backend::DirectML, Backend::CPU };
#elif defined(__APPLE__)
constexpr Backend midiBackends[]{ Backend::CoreML, Backend::CPU };
#else
constexpr Backend midiBackends[]{ Backend::CPU };
#endif

/** The network run on one segment's features: S and ctx, valid until the next call. */
using Net = std::function<std::pair<const float*, const float*> (std::vector<float>& features, int T)>;

struct BadGpuOutput : std::runtime_error
{
    BadGpuOutput() : std::runtime_error ("the MIDI model gave invalid output on the GPU") {}
};

/** ONNX Runtime takes native paths (wide strings on Windows); `path` is UTF-8. */
std::unique_ptr<Ort::Session> openSession (const std::string& path, Backend backend = Backend::CPU)
{
    auto& env = ortEnv(); // initialises the ONNX Runtime C++ API table before SessionOptions is made
    Ort::SessionOptions so;
    configureOrtSession (so, backend == Backend::CPU);
    if (backend == Backend::DirectML) appendDirectML (so);
    const std::filesystem::path p (std::u8string (path.begin(), path.end()));
    return std::make_unique<Ort::Session> (env, p.c_str(), so);
}

Ort::Value tensor (std::vector<float>& data, const std::vector<int64_t>& shape)
{
    ortEnv();
    auto mem = Ort::MemoryInfo::CreateCpu (OrtArenaAllocator, OrtMemTypeDefault);
    return Ort::Value::CreateTensor<float> (mem, data.data(), data.size(), shape.data(), shape.size());
}

const float* requireFloatTensor (const Ort::Value& val, std::size_t expectedElements, const char* name)
{
    if (!val.IsTensor()) throw std::runtime_error (std::string (name) + " is not a tensor");
    const auto info = val.GetTensorTypeAndShapeInfo();
    if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
        throw std::runtime_error (std::string (name) + " is not float32");
    if (info.GetElementCount() != expectedElements)
        throw std::runtime_error (std::string (name) + " has unexpected element count");
    return val.GetTensorData<float>();
}

int clampVelocity (long v) { return (int) std::clamp (v, 1L, 127L); }

// ============================================================================ Transkun
// From transkun 2.0.1's ModelTransformer.py and pretrained/2.0.conf.
namespace tk
{
constexpr int rate = 44100, hopSize = 1024, windowSize = 4096, bins = windowSize / 2 + 1;
constexpr int mels = 229, windows = 6, tracks = 90, ctxSize = 256;
constexpr double eps = 1e-5;
constexpr double segmentSeconds = 16, stepSeconds = 8;
constexpr int padSamples = 352'800;     // ceil((16 - 8) * fs)
constexpr int stepSize = 345 * hopSize; // ceil(8 * fs / hop) * hop
constexpr int segmentSize = 705'600;    // ceil(16 * fs)
constexpr int startFrame = 344;         // floor(8 * fs / hop)
constexpr int lastFrame = 689;          // round(segmentSize / hop)
constexpr int stepFrames = stepSize / hopSize;
/** Track k is a pedal (controller 64 or 67, stored negative) or MIDI note 21..108. */
constexpr int symbol (int k) { return k == 0 ? -64 : k == 1 ? -67 : k + 19; }
} // namespace tk

struct TkNote
{
    double start, end;
    int symbol, velocity;
    bool hasOnset, hasOffset;
};

bool earlier (const TkNote& a, const TkNote& b)
{
    return std::tie (a.start, a.end, a.symbol) < std::tie (b.start, b.end, b.symbol);
}

/** ContinuousBernoulli(logits).mean, as torch computes it (a Taylor series near p = 0.5). */
double continuousBernoulliMean (double logit)
{
    if (!std::isfinite (logit)) return 0.5;
    const double p = 1.0 / (1.0 + std::exp (-std::clamp (logit, -40.0, 40.0)));
    if (p > 0.499 && p < 0.501)
    {
        const double x = p - 0.5;
        return 0.5 + (1.0 / 3.0 + 16.0 / 45.0 * x * x) * x;
    }
    return p / (2.0 * p - 1.0) + 1.0 / (std::log1p (-p) - std::log (p));
}

/** Transkun's resolveOverlapping: a note cut short where the next one on the same key starts;
    notes left with no length dropped. */
std::vector<TkNote> resolveOverlapping (std::vector<TkNote> notes)
{
    std::stable_sort (notes.begin(), notes.end(), earlier);
    std::map<int, std::size_t> lastOf;
    for (std::size_t i = 0; i < notes.size(); ++i)
    {
        if (const auto it = lastOf.find (notes[i].symbol); it != lastOf.end() && notes[it->second].end > notes[i].start)
            notes[it->second].end = notes[i].start;
        lastOf[notes[i].symbol] = i;
    }
    std::stable_sort (notes.begin(), notes.end(), earlier);
    std::erase_if (notes, [] (const TkNote& n) { return !(n.start < n.end); });
    return notes;
}
} // namespace

namespace transcription
{
std::vector<std::vector<std::pair<int, int>>> semiCrfDecode (const float* S, int T, int K,
                                                             const std::vector<int>& forcedStart)
{
    if (K <= 0) return {};
    if (S == nullptr || T <= 0) return std::vector<std::vector<std::pair<int, int>>> ((std::size_t) K);
    auto s = [&] (int e, int b, int k)
    { return S[((std::size_t) e * (std::size_t) T + (std::size_t) b) * (std::size_t) K + (std::size_t) k]; };
    // q[b]: the best score from frame b on; ptr: for each b, -1 (no note starts at b) or the note's end - b - 1.
    std::vector<float> q ((std::size_t) T * (std::size_t) K);
    std::vector<int> ptr ((std::size_t) std::max (0, T - 1) * (std::size_t) K);
    std::vector<float> best ((std::size_t) K);
    for (int k = 0; k < K; ++k)
        q[(std::size_t) (T - 1) * K + k] = std::max (0.0f, s (T - 1, T - 1, k));
    for (int b = T - 2; b >= 0; --b)
    {
        int* sel = &ptr[(std::size_t) (T - 2 - b) * K];
        for (int k = 0; k < K; ++k)
        {
            best[(std::size_t) k] = q[(std::size_t) (b + 1) * K + k]; // skip this frame (the skip score is 0)
            sel[k] = -1;
        }
        for (int e = b + 1; e < T; ++e)
        {
            const float* row = &S[((std::size_t) e * T + b) * K];
            const float* qe = &q[(std::size_t) e * K];
            for (int k = 0; k < K; ++k)
                if (const float v = qe[k] + row[k]; v > best[(std::size_t) k]) // first maximum wins, like torch.max
                {
                    best[(std::size_t) k] = v;
                    sel[k] = e - b - 1;
                }
        }
        for (int k = 0; k < K; ++k)
            q[(std::size_t) b * K + k] = best[(std::size_t) k] + std::max (0.0f, s (b, b, k));
    }

    std::vector<std::vector<std::pair<int, int>>> result ((std::size_t) K);
    for (int k = 0; k < K; ++k)
    {
        auto& out = result[(std::size_t) k];
        int j = k < (int) forcedStart.size() ? std::clamp (forcedStart[(std::size_t) k], 0, T) : 0;
        while (j < T - 1)
        {
            const int sel = ptr[(std::size_t) (T - j - 2) * K + k];
            if (s (j, j, k) > 0) out.emplace_back (j, j);
            if (sel < 0)
                ++j;
            else
            {
                const int e = sel + j + 1;
                out.emplace_back (j, e);
                j = e;
            }
        }
        if (T > 0 && s (T - 1, T - 1, k) > 0) out.emplace_back (T - 1, T - 1);
    }
    return result;
}

std::vector<float> transkunFeatures (const std::vector<const float*>& channels, int length,
                                     const std::vector<float>& frontEnd, int& nFrames)
{
    using namespace tk;
    nFrames = (length + hopSize - 1) / hopSize + 1;
    const int leftPad = windowSize / 2;
    const auto padded = (std::size_t) ((nFrames - 1) * hopSize + windowSize);
    const float* win = frontEnd.data();
    const float* freq2mels = frontEnd.data() + windows * windowSize; // [bins][mels]

    // Each channel framed as torch's unfold over the zero-padded segment.
    std::vector<std::vector<float>> x;
    for (const float* c : channels)
    {
        auto& v = x.emplace_back (padded, 0.0f);
        std::copy (c, c + length, v.begin() + leftPad);
    }

    // Gain normalisation over every frame of every channel (overlapping samples count once per frame),
    // with torch.std's unbiased estimate.
    double sum = 0, sumSq = 0;
    for (const auto& v : x)
        for (int f = 0; f < nFrames; ++f)
            for (int i = 0; i < windowSize; ++i)
            {
                const double s = v[(std::size_t) (f * hopSize + i)];
                sum += s;
                sumSq += s * s;
            }
    const double count = (double) x.size() * nFrames * windowSize;
    const double mean = sum / count;
    const double stdDev = std::sqrt (std::max (0.0, (sumSq - sum * mean) / (count - 1)));
    const float scale = (float) (1.0 / (stdDev + 1e-8)), offset = (float) mean;

    // Only the non-zero part of each mel filter is used.
    std::vector<std::pair<int, int>> range ((std::size_t) mels, { bins, 0 });
    for (int b = 0; b < bins; ++b)
        for (int m = 0; m < mels; ++m)
            if (freq2mels[(std::size_t) b * mels + m] != 0.0f)
            {
                range[(std::size_t) m].first = std::min (range[(std::size_t) m].first, b);
                range[(std::size_t) m].second = std::max (range[(std::size_t) m].second, b + 1);
            }

#if defined(SIGNALSMITH_USE_ACCELERATE)
    signalsmith::linear::Pow2RealFFT<float> fft (windowSize);
#else
    signalsmith::linear::RealFFT<float> fft (windowSize);
#endif
    std::vector<float> frame ((std::size_t) windowSize), power ((std::size_t) bins);
    std::vector<float> specRe ((std::size_t) windowSize / 2), specIm ((std::size_t) windowSize / 2);
    std::vector<float> out ((std::size_t) nFrames * mels * windows);
    const float norm = 1.0f / (float) windowSize / (float) x.size(); // rfft "ortho" squared, averaged over channels
    const double logEps = std::log (eps);
    for (int f = 0; f < nFrames; ++f)
        for (int w = 0; w < windows; ++w)
        {
            std::fill (power.begin(), power.end(), 0.0f);
            const float* wv = win + (std::size_t) w * windowSize;
            for (const auto& v : x)
            {
                const float* src = &v[(std::size_t) (f * hopSize)];
                for (int i = 0; i < windowSize; ++i)
                    frame[(std::size_t) i] = (src[i] - offset) * scale * wv[i];
                fft.fft (frame.data(), specRe.data(), specIm.data());
                power[0] += specRe[0] * specRe[0];
                power[(std::size_t) bins - 1] += specIm[0] * specIm[0]; // Nyquist, packed with DC
                for (int b = 1; b < bins - 1; ++b)
                    power[(std::size_t) b] += specRe[(std::size_t) b] * specRe[(std::size_t) b] +
                                              specIm[(std::size_t) b] * specIm[(std::size_t) b];
            }
            for (int m = 0; m < mels; ++m)
            {
                double mel = 0;
                for (int b = range[(std::size_t) m].first; b < range[(std::size_t) m].second; ++b)
                    mel += (double) power[(std::size_t) b] * norm * freq2mels[(std::size_t) b * mels + m];
                out[((std::size_t) f * mels + m) * windows + w] = (float) ((std::log (mel + eps) - logEps) / -logEps);
            }
        }
    return out;
}
} // namespace transcription

Transcription transcribe (const std::string& modelPath, const StereoAudio& audio,
                          const std::function<void (double)>& onProgress, const std::atomic<bool>& cancel,
                          const std::string& coremlCache, const std::string& coremlPackage)
{
    using namespace tk;
    const std::filesystem::path model (std::u8string (modelPath.begin(), modelPath.end()));
    auto sibling = [&] (std::string_view name)
    { return model.parent_path() / std::filesystem::path (std::u8string (name.begin(), name.end())); };

    std::vector<float> frontEnd ((std::size_t) windows * windowSize + (std::size_t) bins * mels);
    {
        std::ifstream in (sibling (model::midiFrontEndFile), std::ios::binary);
        in.read (reinterpret_cast<char*> (frontEnd.data()), (std::streamsize) (frontEnd.size() * sizeof (float)));
        if (!in || in.peek() != std::char_traits<char>::eof())
            throw std::runtime_error ("The MIDI model's front end is damaged: " +
                                      std::string (model::midiFrontEndFile));
    }
    const auto u8 = [] (const std::filesystem::path& p)
    {
        const auto s = p.u8string();
        return std::string (s.begin(), s.end());
    };
    auto heads = openSession (u8 (sibling (model::midiHeadsFile))); // small: the CPU is enough
    const char* inNames[]{ "featuresBatch" };
    const char* outNames[]{ "S", "ctx" };
    const char* headInNames[]{ "attr" };
    const char* headOutNames[]{ "velLogits", "ofRaw" };

    // The song padded with 8 s of silence each side, in 16 s segments 8 s apart. The decode of each
    // segment starts where the notes the last one finished ended (forcedStart).
    const auto length = (std::size_t) audio.size() + 2 * (std::size_t) padSamples;
    const int nSegments = (int) ((length + stepSize - 1) / stepSize);
    auto decode = [&] (const Net& net, Backend backend)
    {
        std::vector<int> startPos ((std::size_t) tracks, startFrame);
        std::map<int, std::vector<TkNote>> byType;
        std::vector<float> left ((std::size_t) segmentSize), right ((std::size_t) segmentSize);
        const double frameSeconds = (double) hopSize / rate;

        for (int seg = 0; seg < nSegments; ++seg)
        {
            checkCancel (cancel);
            const auto from = (std::size_t) seg * stepSize;
            for (int i = 0; i < segmentSize; ++i)
            {
                const auto pos = from + (std::size_t) i;
                const bool inSong = pos >= (std::size_t) padSamples && pos - padSamples < audio.size();
                left[(std::size_t) i] = inSong ? audio.left[pos - padSamples] : 0.0f;
                right[(std::size_t) i] = inSong ? audio.right[pos - padSamples] : 0.0f;
            }
            int T = 0;
            auto features = transcription::transkunFeatures ({ left.data(), right.data() }, segmentSize, frontEnd, T);
            const auto [S, ctx] = net (features, T); // ctx: [tracks][T][ctxSize]
            if (backend != Backend::CPU)             // a broken GPU driver gives NaNs instead of failing
            {
                for (std::size_t i = 0, total = (std::size_t) T * T * tracks; i < total; ++i)
                    if (!std::isfinite (S[i])) throw BadGpuOutput();
                for (std::size_t i = 0, total = (std::size_t) tracks * T * ctxSize; i < total; ++i)
                    if (!std::isfinite (ctx[i])) throw BadGpuOutput();
            }
            const auto path = transcription::semiCrfDecode (S, T, tracks, startPos);

            std::vector<float> attr;
            for (int k = 0; k < tracks; ++k)
                for (const auto& [b, e] : path[(std::size_t) k])
                {
                    const float* a = ctx + ((std::size_t) k * T + (std::size_t) b) * ctxSize;
                    const float* z = ctx + ((std::size_t) k * T + (std::size_t) e) * ctxSize;
                    attr.insert (attr.end(), a, a + ctxSize);
                    attr.insert (attr.end(), z, z + ctxSize);
                    for (int d = 0; d < ctxSize; ++d)
                        attr.push_back (a[d] * z[d]);
                }
            const auto nIntervals = (int64_t) (attr.size() / (3 * ctxSize));

            std::vector<TkNote> notes;
            std::vector<int> lastP ((std::size_t) tracks, 0);
            if (nIntervals > 0)
            {
                auto attrIn = tensor (attr, { nIntervals, 3 * ctxSize });
                auto attrOut = heads->Run (Ort::RunOptions{}, headInNames, &attrIn, 1, headOutNames, 2);
                if (attrOut.size() < 2) throw std::runtime_error ("MIDI heads returned incomplete tensors");
                const float* vel = requireFloatTensor (attrOut[0], (std::size_t) nIntervals * 128, "vel");
                const float* of = requireFloatTensor (attrOut[1], (std::size_t) nIntervals * 4, "of");
                std::size_t n = 0;
                for (int k = 0; k < tracks; ++k)
                {
                    double lastEnd = 0;
                    for (const auto& [b, e] : path[(std::size_t) k])
                    {
                        const float* v = vel + n * 128;
                        const float* o = of + n * 4;
                        auto offset = [] (float logit)
                        {
                            const double m = continuousBernoulliMean (logit);
                            return std::isfinite (m) ? std::clamp ((m - 0.5) / 0.99, -0.5, 0.5) : 0.0;
                        };
                        TkNote note;
                        note.symbol = symbol (k);
                        note.velocity = (int) (std::max_element (v, v + 128) - v);
                        note.start = std::max ((b + offset (o[0])) * frameSeconds, lastEnd);
                        note.end = std::max ((e + offset (o[1])) * frameSeconds, note.start + 1e-8);
                        note.hasOnset = b > 0 || o[2] > 0;
                        note.hasOffset = e < lastFrame || o[3] > 0;
                        lastEnd = note.end;
                        if (note.hasOffset) lastP[(std::size_t) k] = e;
                        notes.push_back (note);
                        ++n;
                    }
                }
                std::stable_sort (notes.begin(), notes.end(), earlier);
            }
            for (int k = 0; k < tracks; ++k)
                startPos[(std::size_t) k] = std::max (lastP[(std::size_t) k] - stepFrames, 0);

            // Into song time; a note that carries on from the last segment extends it.
            const double beginTime = (double) from / rate - (segmentSeconds - stepSeconds);
            for (auto e : notes)
            {
                e.start = std::max (e.start + beginTime, 0.0);
                e.end = std::max (e.end + beginTime, e.start);
                auto& list = byType[e.symbol];
                if (!list.empty() && e.start < list.back().end)
                {
                    if (e.hasOnset)
                        list.back() = e;
                    else
                    {
                        list.back().hasOffset = e.hasOffset;
                        list.back().end = std::max (e.end, list.back().end);
                    }
                    continue;
                }
                if (e.hasOnset) list.push_back (e);
            }
            if (onProgress) onProgress ((double) (seg + 1) / nSegments);
        }
        return byType;
    };

    std::map<int, std::vector<TkNote>> byType;
    Transcription result;
    for (const auto backend : midiBackends)
    {
        const bool last = backend == midiBackends[std::size (midiBackends) - 1];
        try
        {
            if (backend == Backend::CoreML)
            {
#if defined(__APPLE__)
                const auto package = coremlPackage.empty()
                                         ? sibling (model::midiCoreMLFile)
                                         : std::filesystem::path (std::u8string (coremlPackage.begin(),
                                                                                 coremlPackage.end()));
                if (coremlCache.empty() || !std::filesystem::is_directory (package)) continue; // not installed
                // Compiled once per conversion, shared by the AU, VST3 and standalone. The manifest names the
                // package's parts by IDs made anew by every conversion (the weights file alone can stay the same).
                const auto cacheBase =
                    std::filesystem::path (std::u8string (coremlCache.begin(), coremlCache.end())) / package.stem();
                const auto mlCache = Separator::coremlCacheFolder (u8 (package / "Manifest.json"), u8 (cacheBase));
                if (mlCache.empty()) continue;
                CoreMLNet ml (u8 (package), mlCache);
                std::vector<std::vector<float>> out;
                byType = decode (
                    [&] (std::vector<float>& features, int T)
                    {
                        ml.run (features.data(), { 1, T, mels, windows }, { "S", "ctx" }, out);
                        if (out[0].size() != (std::size_t) T * T * tracks ||
                            out[1].size() != (std::size_t) tracks * T * ctxSize)
                            throw std::runtime_error ("the Core ML MIDI model is for another segment size");
                        return std::pair<const float*, const float*>{ out[0].data(), out[1].data() };
                    },
                    backend);
#else
                (void) coremlCache; // Core ML is macOS only
                (void) coremlPackage;
#endif
            }
            else
            {
                auto session = openSession (modelPath, backend);
                std::vector<Ort::Value> out;
                byType = decode (
                    [&] (std::vector<float>& features, int T)
                    {
                        auto in = tensor (features, { 1, T, mels, windows });
                        out = session->Run (Ort::RunOptions{}, inNames, &in, 1, outNames, 2);
                        if (out.size() < 2) throw std::runtime_error ("MIDI model returned incomplete tensors");
                        return std::pair{
                            requireFloatTensor (out[0], (std::size_t) T * T * tracks, "S"),
                            requireFloatTensor (out[1], (std::size_t) tracks * T * ctxSize, "ctx")
                        };
                    },
                    backend);
            }
            result.backend = backend;
            break;
        }
        catch (const std::exception& e) // the GPU failed: on to the next backend
        {
            checkCancel (cancel);
            if (last) throw;
            result.fallbackReason = e.what();
        }
    }

    std::vector<TkNote> all;
    for (auto& [symbolValue, list] : byType)
    {
        if (!list.empty()) list.back().hasOffset = true; // a note still held at the end of the song
        for (const auto& e : list)
            if (e.hasOffset) all.push_back (e);
    }
    for (const auto& e : resolveOverlapping (std::move (all)))
    {
        if (e.symbol > 0)
            result.notes.push_back ({ e.symbol, e.start, e.end, clampVelocity (e.velocity) });
        else
            result.pedals.push_back ({ -e.symbol, e.start, e.end, std::clamp (e.velocity, 0, 127) });
    }
    return result;
}
} // namespace juststem
