#pragma once

#include <vector>

namespace juststem
{
/** Band-limited sample-rate conversion. Preserves the time origin and rounds the output frame count down. */
std::vector<float> resample (const std::vector<float>& in, int inRate, int outRate);
void resampleStereo (std::vector<float>& left, std::vector<float>& right, int inRate, int outRate);
} // namespace juststem
