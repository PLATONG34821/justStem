// Shared by the just plug-ins: edit justAudio/shared/tools/Check.h, then run python3 shared/sync.py.
#pragma once

// The developer tests' tiny harness: check() prints one line per check, finishChecks() the verdict.
#include <atomic>
#include <cstdio>
#include <string>

inline std::atomic<int> failures{ 0 };

template <typename Text> // std::string, const char* or juce::String
void check (bool ok, const Text& what)
{
    const char* s = nullptr;
    if constexpr (requires { what.toRawUTF8(); })
        s = what.toRawUTF8();
    else if constexpr (requires { what.c_str(); })
        s = what.c_str();
    else
        s = what;
    std::printf ("  [%s] %s\n", ok ? "ok" : "FAIL", s != nullptr ? s : "(null)");
    std::fflush (stdout); // the line is out even if the next step crashes
    if (!ok) failures.fetch_add (1, std::memory_order_relaxed);
}

/** Prints ALL PASSED / N FAILED and returns the process exit code. */
inline int finishChecks()
{
    const int n = failures.load (std::memory_order_relaxed);
    std::printf ("%s\n", n == 0 ? "ALL PASSED" : (std::to_string (n) + " FAILED").c_str());
    return n == 0 ? 0 : 1;
}
