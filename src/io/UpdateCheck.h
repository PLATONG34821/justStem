// Shared by the just plug-ins: edit justAudio/shared/src/io/UpdateCheck.h, then run python3 shared/sync.py.
#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <thread>

namespace juststem
{
/** Asks GitHub, on a background thread, whether a newer justStem release is out.

    It downloads only the latest release's tag (nothing about the user is sent) and asks at most once a
    day: the answer is cached in paths::supportRoot()/update-check.json. Offline or any error: it stays quiet.
    Skipped when JUSTSTEM_NO_UPDATE_CHECK or JUSTSTEM_DATA_DIR is set (tests, CI, screenshots, or anyone who'd
    rather not).

    Share one between plug-in instances with juce::SharedResourcePointer<UpdateCheck>. */
class UpdateCheck final
{
public:
    UpdateCheck();
    ~UpdateCheck();

    /** Starts the check, the first time it's called: when a plug-in window opens. Not on creating the
        plug-in, as DAWs' plug-in scanners and validators (Logic's auval) create and delete it many
        times, and each delete would wait for the request. Message thread. */
    void start();

    /** The newer release's version (e.g. "0.1.0"), or empty while checking / when up to date. Thread-safe. */
    juce::String newerVersion() const;

    /** The GitHub page with the latest release, to open in a browser. */
    static juce::URL releasePage();

    /** The user dismissed the notice for `version`: don't announce it again. */
    static void dismiss (const juce::String& version);
    static bool wasDismissed (const juce::String& version);

    /** True if `latest` (e.g. "v0.1.0") is a higher version than `current` (e.g. "0.0.2"). */
    static bool isNewer (const juce::String& latest, const juce::String& current);

private:
    struct State;
    static void runCheck (State&);
    std::shared_ptr<State> state;
    std::thread worker;
    bool started = false; // message thread

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UpdateCheck)
};
} // namespace juststem
