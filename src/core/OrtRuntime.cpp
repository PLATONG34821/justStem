#include "OrtRuntime.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winver.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif
#endif

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <unordered_map>

namespace juststem::ort
{
namespace
{
#if defined(_WIN32)
std::string pathToUtf8 (const std::filesystem::path& p)
{
    const auto u8 = p.u8string();
    return { u8.begin(), u8.end() };
}

struct FileVersion
{
    unsigned major = 0, minor = 0;
};

/** The file version of a loaded DLL, or 0.0 when it can't be read. */
FileVersion fileVersion (HMODULE module)
{
    std::wstring path (MAX_PATH, L'\0');
    const DWORD n = GetModuleFileNameW (module, path.data(), (DWORD) path.size());
    if (n == 0 || n >= path.size()) return {};
    path.resize (n);
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW (path.c_str(), &ignored);
    if (size == 0) return {};
    std::vector<char> data (size);
    VS_FIXEDFILEINFO* info = nullptr;
    UINT len = 0;
    if (!GetFileVersionInfoW (path.c_str(), 0, size, data.data()) ||
        !VerQueryValueW (data.data(), L"\\", reinterpret_cast<void**> (&info), &len) || info == nullptr)
        return {};
    return { HIWORD (info->dwFileVersionMS), LOWORD (info->dwFileVersionMS) };
}
#endif

std::uint64_t totalSystemRamBytes() noexcept
{
#if defined(_WIN32)
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof (ms);
    return GlobalMemoryStatusEx (&ms) ? (std::uint64_t) ms.ullTotalPhys : 0;
#elif defined(__APPLE__)
    std::uint64_t mem = 0;
    std::size_t len = sizeof (mem);
    return sysctlbyname ("hw.memsize", &mem, &len, nullptr, 0) == 0 ? mem : 0;
#else
    const long pages = sysconf (_SC_PHYS_PAGES), pageSize = sysconf (_SC_PAGESIZE);
    return pages > 0 && pageSize > 0 ? (std::uint64_t) pages * (std::uint64_t) pageSize : 0;
#endif
}

bool isLowMemorySystem() noexcept
{
    static const bool low = []
    {
        const auto ram = totalSystemRamBytes();
        return ram > 0 && ram <= (9ull << 30); // 8 GB class machines and below
    }();
    return low;
}

struct Runtime
{
    std::unique_ptr<Ort::Env> env;
#if defined(_WIN32)
    using AppendDmlFn = OrtStatus*(ORT_API_CALL*) (OrtSessionOptions*, int);
    AppendDmlFn appendDml = nullptr;
#endif
};

/** Loads justStem's own bundled ONNX Runtime by full path and pins it, so another plug-in or DAW with
    an older onnxruntime in the same process can neither hijack our symbols nor make GetApi return null.
    Heap-allocated so process exit never tears down Ort::Env under a still-finishing abandoned job. */
const Runtime& runtime()
{
    static const Runtime* rt = []
    {
#if defined(_WIN32)
        HMODULE self = nullptr;
        if (!GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 reinterpret_cast<LPCWSTR> (&totalSystemRamBytes), &self))
            throw std::runtime_error ("Couldn't locate the justStem binary");
        std::wstring buf (MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD n = GetModuleFileNameW (self, buf.data(), (DWORD) buf.size());
            if (n == 0) throw std::runtime_error ("Couldn't read the justStem binary path");
            if (n < buf.size() - 1)
            {
                buf.resize (n);
                break;
            }
            buf.resize (buf.size() * 2);
        }
        const auto selfDir = std::filesystem::path (buf).parent_path();
        auto loadDll = [] (const std::filesystem::path& p) -> HMODULE
        {
            if (HMODULE h = LoadLibraryExW (p.c_str(), nullptr,
                                            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS))
                return h;
            return LoadLibraryExW (p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        };
        const auto dmlPath = selfDir / L"DirectML.dll";
        if (std::error_code ec; std::filesystem::exists (dmlPath, ec))
            if (loadDll (dmlPath) != nullptr)
            {
                HMODULE pinnedDml = nullptr;
                GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_PIN, dmlPath.c_str(), &pinnedDml);
            }
        // onnxruntime.dll was built with Visual Studio 17.10+, whose code crashes in _Mtx_lock on a
        // msvcp140.dll older than 14.40. Without one loaded, it gets the copy shipped beside it; but a
        // DAW or another plug-in may have loaded an older one, which it would use instead.
        if (HMODULE crt = GetModuleHandleW (L"msvcp140.dll"))
            if (const auto v = fileVersion (crt); v.major != 0 && (v.major < 14 || (v.major == 14 && v.minor < 40)))
                throw std::runtime_error (
                    "Your DAW has loaded an old Microsoft Visual C++ runtime (" + std::to_string (v.major) + "." +
                    std::to_string (v.minor) +
                    "), which justStem's AI can't run with. Install the latest "
                    "Visual C++ Redistributable (https://aka.ms/vs/17/release/vc_redist.x64.exe) and restart the DAW.");
        const auto ortPath = selfDir / L"onnxruntime.dll";
        HMODULE mod = loadDll (ortPath);
        if (mod == nullptr) throw std::runtime_error ("Couldn't load ONNX Runtime (" + pathToUtf8 (ortPath) + ")");
        HMODULE pinned = nullptr;
        GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_PIN, ortPath.c_str(), &pinned);
        auto getBase = reinterpret_cast<const OrtApiBase*(ORT_API_CALL*) ()> (GetProcAddress (mod, "OrtGetApiBase"));
        auto appendDml = reinterpret_cast<Runtime::AppendDmlFn> (
            GetProcAddress (mod, "OrtSessionOptionsAppendExecutionProvider_DML"));
#else
        Dl_info info{};
        if (!dladdr (reinterpret_cast<const void*> (&totalSystemRamBytes), &info) || info.dli_fname == nullptr)
            throw std::runtime_error ("Couldn't locate the justStem binary");
        const auto selfDir = std::filesystem::path (info.dli_fname).parent_path();
#if defined(__APPLE__)
        const std::filesystem::path candidates[]{ selfDir / "../Frameworks/libonnxruntime.1.dylib",
                                                  selfDir / "libonnxruntime.1.dylib" };
#else
        const std::filesystem::path candidates[]{ selfDir / "libonnxruntime.so.1" };
#endif
        void* mod = nullptr;
        std::string lastErr;
        for (const auto& c : candidates)
        {
            std::error_code ec;
            if (!std::filesystem::exists (c, ec)) continue;
            if ((mod = dlopen (c.c_str(), RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE)) != nullptr) break;
            if (const char* err = dlerror()) lastErr = err;
        }
        if (mod == nullptr)
            throw std::runtime_error ("Couldn't load ONNX Runtime" +
                                      (lastErr.empty() ? std::string() : ": " + lastErr));
        auto getBase = reinterpret_cast<const OrtApiBase* (*)()> (dlsym (mod, "OrtGetApiBase"));
#endif
        if (getBase == nullptr) throw std::runtime_error ("ONNX Runtime is damaged (missing OrtGetApiBase)");
        const OrtApiBase* base = getBase();
        const OrtApi* api = base != nullptr ? base->GetApi (ORT_API_VERSION) : nullptr;
        if (api == nullptr)
            throw std::runtime_error (
                std::string ("Incompatible ONNX Runtime version") +
                (base != nullptr ? std::string (": ") + base->GetVersionString() : std::string()));
        Ort::InitApi (api);
        auto loaded = std::make_unique<Runtime>();
        loaded->env = std::make_unique<Ort::Env> (ORT_LOGGING_LEVEL_ERROR, "justStem");
#if defined(_WIN32)
        loaded->appendDml = appendDml;
#endif
        return loaded.release();
    }();
    return *rt;
}
} // namespace

bool isMemoryCritical() noexcept
{
#if defined(_WIN32)
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof (ms);
    // Under 1 GB of commit charge (RAM + pagefile) left: a multi-GB CPU fallback would starve the DAW.
    if (GlobalMemoryStatusEx (&ms)) return ms.ullAvailPageFile < (1024ull << 20);
#endif
    return false;
}

std::unique_ptr<Ort::Session> openSession (const std::string& path, Backend backend, const std::string& coremlCache)
{
    auto& env = *runtime().env; // must exist before SessionOptions or an execution provider is created
    Ort::SessionOptions so;
    so.SetGraphOptimizationLevel (GraphOptimizationLevel::ORT_ENABLE_ALL);
    so.SetIntraOpNumThreads (isLowMemorySystem() ? 2 : 0); // 0, ORT's default: one per performance core
    if (backend == Backend::CPU && isLowMemorySystem())
    {
        so.DisableCpuMemArena();
        so.DisableMemPattern();
    }
    if (backend == Backend::CoreML)
    {
        // CPUAndGPU, not ALL: leaving out the Neural Engine loads a cached model in ~1 s instead
        // of ~50 s and runs ~3x faster (M4, HT-Demucs 2.0 s vs 5.7 s for 12 s of audio).
        std::unordered_map<std::string, std::string> opts{ { "ModelFormat", "MLProgram" },
                                                           { "MLComputeUnits", "CPUAndGPU" } };
        if (!coremlCache.empty()) opts["ModelCacheDirectory"] = coremlCache;
        so.AppendExecutionProvider ("CoreML", opts);
    }
    if (backend == Backend::DirectML)
    {
#if defined(_WIN32)
        if (runtime().appendDml == nullptr)
            throw std::runtime_error ("DirectML is not available in this ONNX Runtime build");
        // Required by the DirectML execution provider.
        so.DisableMemPattern();
        so.SetExecutionMode (ExecutionMode::ORT_SEQUENTIAL);
        Ort::ThrowOnError (runtime().appendDml (so, 0)); // default GPU
#else
        throw std::runtime_error ("DirectML is Windows only");
#endif
    }
    // ONNX Runtime takes native paths (wide strings on Windows).
    const std::filesystem::path native (std::u8string (path.begin(), path.end()));
    return std::make_unique<Ort::Session> (env, native.c_str(), so);
}

Ort::Value tensor (std::vector<float>& data, const std::vector<std::int64_t>& shape)
{
    const auto mem = Ort::MemoryInfo::CreateCpu (OrtArenaAllocator, OrtMemTypeDefault);
    return Ort::Value::CreateTensor<float> (mem, data.data(), data.size(), shape.data(), shape.size());
}

const float* floats (const Ort::Value& output, std::size_t expectedElements, const char* name)
{
    if (!output.IsTensor()) throw std::runtime_error (std::string (name) + " is not a tensor");
    const auto info = output.GetTensorTypeAndShapeInfo();
    if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
        throw std::runtime_error (std::string (name) + " is not float32");
    if (info.GetElementCount() != expectedElements)
        throw std::runtime_error (std::string (name) + " has unexpected element count");
    return output.GetTensorData<float>();
}
} // namespace juststem::ort
