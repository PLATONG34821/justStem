#pragma once

#include <signalsmith-linear/fft.h>

namespace juststem
{
/** The faster real FFT for power-of-two sizes: with Accelerate that's the Pow2 one, which is a slow reference
    version without it. DC and Nyquist come packed into bin 0. */
#if defined(SIGNALSMITH_USE_ACCELERATE)
using Pow2Fft = signalsmith::linear::Pow2RealFFT<float>;
#else
using Pow2Fft = signalsmith::linear::RealFFT<float>;
#endif
} // namespace juststem
