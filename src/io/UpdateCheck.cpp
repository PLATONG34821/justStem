// Shared by the just plug-ins: edit justAudio/shared/src/io/UpdateCheck.cpp, then run python3 shared/sync.py.
#include "UpdateCheck.h"

#include "SupportPaths.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <atomic>
#include <mutex>
#include <utility>

#ifndef JUSTSTEM_VERSION
#error "JUSTSTEM_VERSION must be defined (CMakeLists.txt sets it from the project version)"
#endif

namespace juststem
{
void pinPluginBinary() noexcept
{
    static std::mutex pinLock;
    static bool pinned = false;
    const std::lock_guard<std::mutex> guard (pinLock);
    if (pinned) return;
#if defined(_WIN32)
    HMODULE self = nullptr;
    if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR> (&pinned), &self) != 0 &&
        self != nullptr)
    {
        pinned = true;
    }
#else
    Dl_info info{};
    if (dladdr (static_cast<const void*> (&pinned), &info) != 0 && info.dli_fname != nullptr &&
        dlopen (info.dli_fname, RTLD_LAZY | RTLD_NOLOAD | RTLD_NODELETE) != nullptr)
    {
        pinned = true;
    }
#endif
}

struct UpdateCheck::State
{
    juce::CriticalSection lock;
    juce::String newer;
    juce::WebInputStream* activeStream = nullptr;
    std::atomic<bool> stop{ false };
    std::atomic<bool> finished{ false };

    static juce::String fetchLatestTag (State& s);
};

namespace
{
constexpr const char* repo = "PLATONG34821/justStem";
constexpr juce::int64 checkEveryMs = 24 * 60 * 60 * 1000;
constexpr juce::int64 retryBackoffMs = 60 * 60 * 1000;

juce::File cacheFile() { return paths::supportRoot().getChildFile ("update-check.json"); }

juce::File dismissedFile() { return paths::supportRoot().getChildFile ("update-dismissed.txt"); }

juce::String stripV (const juce::String& tag) { return tag.trim().trimCharactersAtStart ("vV"); }

bool isAsciiDigits (const juce::String& s, int maxLen)
{
    return s.isNotEmpty() && s.length() <= maxLen && s.containsOnly ("0123456789");
}

bool parseSemver (const juce::String& raw, int& major, int& minor, int& patch, juce::String& prerelease)
{
    const auto trimmed = stripV (raw);
    if (trimmed.isEmpty() || trimmed.length() > 64) return false;
    for (int i = 0; i < trimmed.length(); ++i)
    {
        const auto ch = trimmed[i];
        if (ch <= 0x20 || ch >= 0x7f) return false;
    }

    const int dash = trimmed.indexOfChar ('-');
    const auto core = dash >= 0 ? trimmed.substring (0, dash) : trimmed;
    if (dash >= 0)
    {
        prerelease = trimmed.substring (dash + 1);
        if (prerelease.isEmpty() || prerelease.length() > 32 ||
            !prerelease.containsOnly ("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.-"))
            return false;
    }
    else
    {
        prerelease.clear();
    }

    juce::StringArray parts;
    parts.addTokens (core, ".", {});
    if (parts.size() != 3) return false;
    if (!isAsciiDigits (parts[0], 5) || !isAsciiDigits (parts[1], 5) || !isAsciiDigits (parts[2], 5)) return false;

    major = parts[0].getIntValue();
    minor = parts[1].getIntValue();
    patch = parts[2].getIntValue();
    return true;
}

juce::var readBoundedCacheJson (const juce::File& file)
{
    if (!file.existsAsFile() || file.isSymbolicLink()) return {};
    juce::FileInputStream in (file);
    if (!in.openedOk()) return {};
    constexpr int maxCacheBytes = 4096;
    char buf[maxCacheBytes + 1]{};
    const int n = in.read (buf, maxCacheBytes + 1);
    if (n <= 0 || n > maxCacheBytes) return {};
    return juce::JSON::parse (juce::String::fromUTF8 (buf, n));
}
} // namespace

juce::String UpdateCheck::State::fetchLatestTag (State& s)
{
    if (s.stop.load()) return {};
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + 5500.0;
    const juce::URL url ("https://api.github.com/repos/" + juce::String (repo) + "/releases/latest");
    juce::WebInputStream stream (url, false);
    stream.withConnectionTimeout (5000)
        .withNumRedirectsToFollow (0)
        .withExtraHeaders ("Accept: application/vnd.github+json\r\n"
                           "User-Agent: justStem\r\n"); // GitHub refuses requests without one

    {
        const juce::ScopedLock sl (s.lock);
        if (s.stop.load()) return {};
        s.activeStream = &stream;
    }
    struct StreamReset
    {
        State& st;
        ~StreamReset()
        {
            const juce::ScopedLock sl (st.lock);
            st.activeStream = nullptr;
        }
    } streamReset{ s };

    if (!stream.connect (nullptr) || stream.getStatusCode() != 200 || s.stop.load()) return {};

    // Bounded chunked read so a stalled stream or captive portal can neither hang forever nor fill RAM.
    juce::MemoryOutputStream body;
    char buf[4096];
    constexpr std::size_t maxBytes = 256 * 1024;
    for (;;)
    {
        if (s.stop.load() || juce::Time::getMillisecondCounterHiRes() > deadline) return {};
        const int n = stream.read (buf, (int) sizeof (buf));
        if (n <= 0) break;
        body.write (buf, (std::size_t) n);
        if (body.getDataSize() > maxBytes) return {};
    }
    if (s.stop.load()) return {};
    const auto rawTag = juce::JSON::parse (body.toUTF8())["tag_name"].toString();
    int maj = 0, min = 0, pat = 0;
    juce::String pre;
    return parseSemver (rawTag, maj, min, pat, pre) ? stripV (rawTag) : juce::String();
}

void UpdateCheck::runCheck (State& s)
{
    JUCE_AUTORELEASEPOOL
    try
    {
        const auto file = cacheFile();
        const auto cache = readBoundedCacheJson (file);
        const auto now = juce::Time::currentTimeMillis();
        auto tag = cache["tag"].toString();
        auto checked = (juce::int64) cache["checked"];

        if (tag.isNotEmpty())
        {
            int maj = 0, min = 0, pat = 0;
            juce::String pre;
            if (!parseSemver (tag, maj, min, pat, pre))
            {
                tag.clear();
                checked = 0;
            }
            else
            {
                tag = stripV (tag);
            }
        }

        if (checked <= 0 || now - checked > checkEveryMs || checked > now)
        {
            const auto fetched = State::fetchLatestTag (s);
            if (s.stop.load())
            {
                s.finished = true;
                return;
            }
            if (fetched.isNotEmpty())
            {
                tag = fetched;
                auto* obj = new juce::DynamicObject();
                obj->setProperty ("tag", tag);
                obj->setProperty ("checked", now);
                (void) file.replaceWithText (juce::JSON::toString (juce::var (obj)));
            }
            else if (file.getParentDirectory().isDirectory())
            {
                auto* obj = new juce::DynamicObject();
                obj->setProperty ("tag", tag);
                obj->setProperty ("checked", now - checkEveryMs + retryBackoffMs);
                (void) file.replaceWithText (juce::JSON::toString (juce::var (obj)));
            }
        }

        if (!s.stop.load() && isNewer (tag, JUSTSTEM_VERSION))
        {
            const juce::ScopedLock sl (s.lock);
            s.newer = stripV (tag);
        }
    }
    catch (...)
    {
    }
    s.finished = true;
}

UpdateCheck::UpdateCheck() : state (std::make_shared<State>()) {}

void UpdateCheck::start()
{
    if (std::exchange (started, true)) return;
    if (!paths::updateCheckDisabled()) worker = std::thread ([s = state] { runCheck (*s); });
}

UpdateCheck::~UpdateCheck()
{
    state->stop = true;
    {
        const juce::ScopedLock sl (state->lock);
        if (state->activeStream != nullptr) state->activeStream->cancel();
    }
    if (worker.joinable())
    {
        for (int waited = 0; waited < 100 && !state->finished.load(); waited += 5)
            juce::Thread::sleep (5);
        if (state->finished.load())
            worker.join();
        else
        {
            // Don't block the DAW's main thread or force-kill a thread stuck inside OS DNS;
            // `state` stays alive via shared_ptr and exits right after the lookup times out.
            pinPluginBinary();
            worker.detach();
        }
    }
}

juce::String UpdateCheck::newerVersion() const
{
    const juce::ScopedLock sl (state->lock);
    return state->newer;
}

juce::URL UpdateCheck::releasePage()
{
    return juce::URL ("https://github.com/" + juce::String (repo) + "/releases/latest");
}

namespace
{
juce::CriticalSection dismissedLock;
juce::String dismissedPath;
juce::Time dismissedMtime;
juce::String dismissedCached;
} // namespace

void UpdateCheck::dismiss (const juce::String& version)
{
    const auto file = dismissedFile();
    (void) file.replaceWithText (version);
    const juce::ScopedLock sl (dismissedLock);
    dismissedPath = file.getFullPathName();
    dismissedMtime = file.getLastModificationTime();
    dismissedCached = version;
}

bool UpdateCheck::wasDismissed (const juce::String& version)
{
    const auto file = dismissedFile();
    const auto path = file.getFullPathName();
    const auto mtime = file.getLastModificationTime();
    const juce::ScopedLock sl (dismissedLock);
    if (dismissedPath != path || dismissedMtime != mtime)
    {
        dismissedCached = file.existsAsFile() ? file.loadFileAsString().trim() : juce::String();
        dismissedPath = path;
        dismissedMtime = mtime;
    }
    return dismissedCached.isNotEmpty() && dismissedCached == version;
}

bool UpdateCheck::isNewer (const juce::String& latest, const juce::String& current)
{
    int lMaj = 0, lMin = 0, lPat = 0;
    int cMaj = 0, cMin = 0, cPat = 0;
    juce::String lPre, cPre;
    if (!parseSemver (latest, lMaj, lMin, lPat, lPre)) return false;
    if (!parseSemver (current, cMaj, cMin, cPat, cPre)) return false;
    if (lMaj != cMaj) return lMaj > cMaj;
    if (lMin != cMin) return lMin > cMin;
    if (lPat != cPat) return lPat > cPat;
    // Prerelease < release (e.g. 0.1.0 is newer than 0.1.0-rc1; 0.0.5-test is NOT newer than 0.0.5).
    return lPre.isEmpty() && cPre.isNotEmpty();
}
} // namespace juststem
