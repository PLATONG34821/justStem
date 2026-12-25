#pragma once

#include "Separator.h" // Backend

#include <onnxruntime_cxx_api.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/** ONNX Runtime, as Separator.cpp and Transcriber.cpp run their models with it. */
namespace juststem::ort
{
/** The model at `path` (UTF-8), ready to run on `backend`. `coremlCache` is the folder where CoreML may keep
    this model compiled (none when empty). The first call loads justStem's own ONNX Runtime; until then the
    C++ API has no functions to call, so make other Ort objects after a session.
    Throws std::runtime_error or Ort::Exception. */
std::unique_ptr<Ort::Session> openSession (const std::string& path, Backend backend,
                                           const std::string& coremlCache = {});

/** `data` as a model's input: not copied, so it has to stay where it is. */
Ort::Value tensor (std::vector<float>& data, const std::vector<std::int64_t>& shape);

/** The values of a model's output. Throws std::runtime_error unless there are `expectedElements` floats. */
const float* floats (const Ort::Value& output, std::size_t expectedElements, const char* name);

/** Windows: whether so little memory is left that a model on the CPU would starve the DAW. */
bool isMemoryCritical() noexcept;
} // namespace juststem::ort
