#include "YouTube.h"
#include "AudioFiles.h"
#include "ToolInstaller.h"

#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace juststem
{
DownloadedAudio& DownloadedAudio::operator= (DownloadedAudio&& other) noexcept
{
    if (this != &other)
    {
        deleteFolder();
        file = std::move (other.file);
        title = std::move (other.title);
        folder = std::exchange (other.folder, juce::File());
    }
    return *this;
}

void DownloadedAudio::deleteFolder()
{
    if (folder.isAChildOf (paths::downloads())) folder.deleteRecursively();
}

juce::String normalizeYouTubeLink (const juce::String& text)
{
    auto t = text.trim();
    if (t.isEmpty() || t.length() > 2048) return {};

    // Reject control chars, spaces, quotes, backslashes, and shell/argument delimiters across the entire URL
    // (on Windows, JUCE ChildProcess does not escape tab or backslash-quote).
    for (int i = 0; i < t.length(); ++i)
    {
        const auto ch = t[i];
        if (ch <= 0x20 || ch == 0x7f || ch == '"' || ch == '\\' || ch == '<' || ch == '>' || ch == '{' ||
            ch == '}' || ch == '|' || ch == '^' || ch == '`')
            return {};
    }

    if (!t.contains ("://"))
        t = "https://" + t;
    else if (t.startsWithIgnoreCase ("http://"))
        t = "https://" + t.substring (7);
    else if (!t.startsWithIgnoreCase ("https://"))
        return {};
    else
        t = "https://" + t.substring (8);

    const auto afterScheme = t.substring (8);
    const int end = afterScheme.indexOfAnyOf ("/?#");
    const auto authority = end >= 0 ? afterScheme.substring (0, end) : afterScheme;
    if (authority.isEmpty() || authority.containsAnyOf ("@:")) return {};

    const auto host = authority.toLowerCase();
    const bool allowedHost = (host == "youtube.com" || host == "www.youtube.com" || host == "m.youtube.com" ||
                              host == "music.youtube.com" || host == "youtu.be");
    if (!allowedHost) return {};

    const auto pathAndQuery = end >= 0 ? afterScheme.substring (end) : juce::String();
    if (pathAndQuery.isEmpty() || pathAndQuery == "/" || pathAndQuery.startsWithIgnoreCase ("/redirect"))
        return {};
    return t;
}

bool isYouTubeLink (const juce::String& text) { return normalizeYouTubeLink (text).isNotEmpty(); }

void readUtf8Lines (std::string& pending, const char* data, int bytes, bool eof,
                    const std::function<void (const juce::String&)>& onLine)
{
    if (bytes > 0) pending.append (data, (std::size_t) bytes);
    std::size_t start = 0;
    for (;;)
    {
        const auto nl = pending.find ('\n', start);
        if (nl == std::string::npos) break;
        onLine (juce::String::fromUTF8 (pending.data() + start, (int) (nl - start)).trim());
        start = nl + 1;
    }
    pending.erase (0, start);
    if (eof && !pending.empty())
    {
        onLine (juce::String::fromUTF8 (pending.data(), (int) pending.size()).trim());
        pending.clear();
    }
}

DownloadedAudio downloadYouTubeAudio (const juce::String& link, const ProgressCallback& progress,
                                      const std::atomic<bool>& cancel)
{
    const auto normalized = normalizeYouTubeLink (link);
    if (normalized.isEmpty()) throw std::runtime_error ("That doesn't look like a YouTube link");

    const auto ytdlp = ensureYtDlp (progress, cancel);
    const auto deno = ensureDeno (progress, cancel);

    // A folder of its own, so plug-ins downloading at the same time don't meet, and a cancelled or
    // failed download (yt-dlp's .part files) goes with `result`.
    const auto folder = paths::downloads().getChildFile (juce::Uuid().toString());
    if (!folder.createDirectory()) throw std::runtime_error ("Couldn't create download folder");
    DownloadedAudio result (folder);

    const auto denoPath = deno.getFullPathName();
    // No shell is involved, so nothing in `normalized` can run as a command.
    juce::StringArray args{
        ytdlp.getFullPathName(),
        "--ignore-config",
        "--no-playlist",
        "--playlist-items",
        "1",
        "--ies",
        "youtube",
        "--encoding",
        "utf-8",
        // Too long (or live, with no length): refused before anything is downloaded; yt-dlp exits with 101.
        "--break-match-filters",
        "duration <= " + juce::String ((int) maxSongSeconds),
    };
    if (!denoPath.containsChar (','))
    {
        args.add ("--js-runtimes");
        args.add ("deno:" + denoPath);
    }
    args.addArray ({ "-f", "bestaudio[ext=m4a]/bestaudio[acodec^=mp4a]", "-o",
                     folder.getChildFile ("%(id)s.%(ext)s").getFullPathName(), "--no-simulate", "--newline",
                     "--progress", "--progress-template", "download:juststem-progress %(progress._percent_str)s",
                     "--print", "before_dl:juststem-title %(title)s", "--print",
                     "after_move:juststem-file %(filepath)s", "--", normalized });

    if (progress) progress ("Getting audio", 0.0);
    juce::ChildProcess proc;
    if (!proc.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr))
        throw std::runtime_error ("Couldn't start yt-dlp");

    // Synchronize proc.kill() vs proc.isRunning() so waitpid() cannot reap the PID before kill().
    std::mutex procMutex;
    bool procExited = false;
    const double startMs = juce::Time::getMillisecondCounterHiRes();
    double lastActivityMs = startMs;
    constexpr double kMaxTotalMs = 15.0 * 60.0 * 1000.0;
    constexpr double kMaxIdleMs = 180.0 * 1000.0;

    // readProcessOutput waits until its buffer is full or yt-dlp exits, which can be a long time while
    // yt-dlp prints nothing; this watcher ends yt-dlp on cancel or stall so the read returns.
    struct Watcher
    {
        std::atomic<bool> done{ false };
        std::thread thread;
        void stop()
        {
            done = true;
            if (thread.joinable()) thread.join();
        }
        ~Watcher() { stop(); }
    } watcher;
    watcher.thread = std::thread (
        [&]
        {
            while (!watcher.done.load())
            {
                const double now = juce::Time::getMillisecondCounterHiRes();
                if (cancel.load() || (now - startMs > kMaxTotalMs))
                {
                    const std::lock_guard<std::mutex> lock (procMutex);
                    if (!procExited) proc.kill();
                    return;
                }
                juce::Thread::sleep (50);
            }
        });

    std::string pending;
    juce::String errors;
    auto handleLine = [&] (const juce::String& line)
    {
        if (line.startsWith ("juststem-title "))
            result.title = line.fromFirstOccurrenceOf (" ", false, false);
        else if (line.startsWith ("juststem-file "))
        {
            const auto rawPath = line.fromFirstOccurrenceOf (" ", false, false).trim();
            if (rawPath.isNotEmpty())
            {
                const auto candidate =
                    juce::File::isAbsolutePath (rawPath) ? juce::File (rawPath) : folder.getChildFile (rawPath);
                if (candidate.isAChildOf (folder) && !candidate.isSymbolicLink() && candidate.existsAsFile())
                    result.file = candidate;
            }
        }
        else if (line.startsWith ("juststem-progress "))
        {
            const auto pct = line.fromFirstOccurrenceOf (" ", false, false).retainCharacters ("0123456789.");
            if (progress && pct.isNotEmpty()) progress ("Getting audio", pct.getDoubleValue() / 100.0);
        }
        else if (line.startsWith ("ERROR"))
            errors << line << "\n";
        else if (line.startsWith ("WARNING"))
        {
            DBG (line);
        }
    };
    char buf[256]; // small, so progress lines arrive as they're printed
    for (;;)
    {
        if (cancel.load())
        {
            {
                const std::lock_guard<std::mutex> lock (procMutex);
                if (!procExited) proc.kill();
            }
            watcher.stop();
            throw std::runtime_error ("cancelled");
        }
        const int n = proc.readProcessOutput (buf, sizeof (buf));
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (n <= 0)
        {
            bool running = false;
            {
                const std::lock_guard<std::mutex> lock (procMutex);
                running = !procExited && proc.isRunning();
                if (!running) procExited = true;
            }
            if (!running)
            {
                readUtf8Lines (pending, nullptr, 0, true, handleLine);
                break;
            }
            if (now - startMs > kMaxTotalMs || now - lastActivityMs > kMaxIdleMs)
            {
                {
                    const std::lock_guard<std::mutex> lock (procMutex);
                    if (!procExited) proc.kill();
                }
                watcher.stop();
                throw std::runtime_error ("YouTube download timed out");
            }
            juce::Thread::sleep (20);
            continue;
        }
        lastActivityMs = now;
        readUtf8Lines (pending, buf, n, false, handleLine);
    }
    watcher.stop();

    if (proc.getExitCode() == 101)
        throw std::runtime_error (std::string (songTooLong().what()) + ", and neither are live streams");
    if (proc.getExitCode() != 0 || !result.file.isAChildOf (folder) || result.file.isSymbolicLink() ||
        !result.file.existsAsFile())
    {
        auto msg = errors.trim();
        if (msg.containsIgnoreCase ("Sign in to confirm") || msg.containsIgnoreCase ("bot"))
            msg = "YouTube asked to confirm you're not a bot. Try again later, or download the song and drop the file "
                  "in.";
        else if (msg.containsIgnoreCase ("Requested format is not available"))
            msg = "This video has no AAC audio stream. Download the song yourself and drop the file in.";
        else if (msg.isEmpty())
            msg = "yt-dlp failed (exit code " + juce::String (proc.getExitCode()) + ")";
        throw std::runtime_error (msg.toStdString());
    }
    if (result.title.isEmpty()) result.title = result.file.getFileNameWithoutExtension();
    return result;
}
} // namespace juststem
