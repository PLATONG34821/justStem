#include "Resampler.h"

#include <CDSPResampler.h>

#include <cstdint>
#include <future>
#include <limits>
#include <stdexcept>

namespace juststem
{
std::vector<float> resample (const std::vector<float>& in, int inRate, int outRate)
{
    if (inRate <= 0 || outRate <= 0) throw std::invalid_argument ("Invalid sample rate for resampling");
    if (inRate == outRate || in.empty()) return in;

    constexpr auto maxFrames = std::numeric_limits<int>::max();
    if (in.size() > (std::size_t) maxFrames) throw std::length_error ("Audio is too long to resample");
    const auto frames = (std::int64_t) in.size() * outRate / inRate;
    if (frames > maxFrames) throw std::length_error ("Resampled audio would be too long");
    if (frames == 0) return {};

    constexpr int blockSize = 4096;
    constexpr double transitionPercent = 4.0;
    constexpr double stopbandDb = 145.0;
    r8b::CDSPResampler converter (inRate, outRate, blockSize, transitionPercent, stopbandDb);
    std::vector<float> out ((std::size_t) frames);
    converter.oneshot (in.data(), (int) in.size(), out.data(), (int) frames);
    return out;
}

void resampleStereo (std::vector<float>& left, std::vector<float>& right, int inRate, int outRate)
{
    if (inRate <= 0 || outRate <= 0) throw std::invalid_argument ("Invalid sample rate for resampling");
    if (inRate == outRate || left.empty()) return;
    if (left == right)
    {
        auto converted = resample (left, inRate, outRate);
        right = converted;
        left.swap (converted);
        return;
    }
    auto rightJob = std::async (std::launch::async, [&] { return resample (right, inRate, outRate); });
    auto converted = resample (left, inRate, outRate);
    right = rightJob.get();
    left.swap (converted);
}
} // namespace juststem
