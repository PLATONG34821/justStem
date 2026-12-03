// Shared by the just plug-ins: edit justAudio/shared/src/core/Loudness.h, then run python3 shared/sync.py.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
namespace juststem
{
inline std::array<std::array<double, 5>, 2> kWeightingCoefficients (double fs)
{
    // Exact ITU-R BS.1770-4 K-weighting derived for arbitrary sample rate.
    const double safeFs = (std::isfinite (fs) && fs >= 8000.0) ? std::min (fs, 768000.0) : 48000.0;
    std::array<std::array<double, 5>, 2> c{};
    {
        const double G = 3.999843853973347, f0 = 1681.974450955533, Q = 0.7071752369554196;
        const double K = std::tan (std::numbers::pi * f0 / safeFs);
        const double Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        c[0] = { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (std::numbers::pi * f0 / safeFs);
        const double a0 = 1.0 + K / Q + K * K;
        c[1] = { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
    return c;
}
} // namespace juststem
