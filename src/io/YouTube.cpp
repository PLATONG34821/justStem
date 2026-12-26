#include "YouTube.h"
#include "AudioFiles.h"
#include "ToolInstaller.h"

#include <reproc/reproc.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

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

    // Reject control characters and argument delimiters anywhere in the submitted URL.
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

    // Drop any #fragment and split path / query.
    const int hashPos = pathAndQuery.indexOfChar ('#');
    const auto withoutFrag = hashPos >= 0 ? pathAndQuery.substring (0, hashPos) : pathAndQuery;
    const int queryPos = withoutFrag.indexOfChar ('?');
    const auto path = queryPos >= 0 ? withoutFrag.substring (0, queryPos) : withoutFrag;
    const auto query = queryPos >= 0 ? withoutFrag.substring (queryPos + 1) : juce::String();
    if (path.isEmpty() || (path == "/" && query.isEmpty())) return {};

    // When a link already names a single video, strip playlist/radio query parameters (list, start_radio, index, rv)
    // so yt-dlp fetches that track directly instead of rejecting or traversing a YouTube Mix / Radio tab.
    if (query.isNotEmpty())
    {
        auto params = juce::StringArray::fromTokens (query, "&", "");
        params.removeEmptyStrings();
        auto hasNonEmptyVideoId = [&]
        {
            for (const auto& p : params)
            {
                const int eq = p.indexOfChar ('=');
                if (eq > 0 && p.substring (0, eq).equalsIgnoreCase ("v") && p.substring (eq + 1).isNotEmpty())
                    return true;
            }
            return false;
        };
        const bool isSingleVideo = (host == "youtu.be" && path.length() > 1) ||
                                   (path.equalsIgnoreCase ("/watch") && hasNonEmptyVideoId()) ||
                                   path.startsWithIgnoreCase ("/shorts/") || path.startsWithIgnoreCase ("/live/") ||
                                   path.startsWithIgnoreCase ("/embed/");
        if (isSingleVideo)
        {
            juce::StringArray kept;
            for (const auto& p : params)
            {
                const int eq = p.indexOfChar ('=');
                const auto key = (eq >= 0 ? p.substring (0, eq) : p).toLowerCase();
                if (key == "list" || key == "start_radio" || key == "index" || key == "rv") continue;
                kept.add (p);
            }
            const auto rebuilt = kept.joinIntoString ("&");
            return "https://" + authority + path + (rebuilt.isNotEmpty() ? ("?" + rebuilt) : juce::String());
        }
    }
    return "https://" + authority + withoutFrag;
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
        "youtube,youtube:tab",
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
    std::vector<const char*> argv;
    for (const auto& arg : args)
        argv.push_back (arg.toRawUTF8());
    argv.push_back (nullptr);

    const std::unique_ptr<reproc_t, decltype (&reproc_destroy)> proc (reproc_new(), reproc_destroy);
    reproc_options options{};
    options.nonblocking = true;
    options.redirect.in.type = REPROC_REDIRECT_DISCARD;
    options.redirect.err.type = REPROC_REDIRECT_STDOUT;
    options.stop.first = { REPROC_STOP_KILL, REPROC_INFINITE };
    if (!proc) throw std::runtime_error ("Couldn't allocate a yt-dlp process");
    if (const auto status = reproc_start (proc.get(), argv.data(), options); status < 0)
        throw std::runtime_error (std::string ("Couldn't start yt-dlp: ") + reproc_strerror (status));

    const auto started = juce::Time::getMillisecondCounterHiRes();
    auto lastOutput = started;
    constexpr int pollMs = 50;
    auto checkDownload = [&]
    {
        if (cancel.load()) throw std::runtime_error ("cancelled");
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (now - started > 900'000.0 || now - lastOutput > 180'000.0)
            throw std::runtime_error ("YouTube download timed out");
    };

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
    reproc_event_source output{ proc.get(), REPROC_EVENT_OUT, 0 };
    std::uint8_t buf[4096];
    for (;;)
    {
        checkDownload();
        const auto ready = reproc_poll (&output, 1, pollMs);
        if (ready == REPROC_EPIPE) break;
        if (ready == REPROC_ETIMEDOUT || ready == 0) continue;
        if (ready < 0) throw std::runtime_error ("Couldn't read yt-dlp output");

        const auto count = reproc_read (proc.get(), REPROC_STREAM_OUT, buf, sizeof (buf));
        if (count == REPROC_EPIPE) break;
        if (count == REPROC_EWOULDBLOCK) continue;
        if (count < 0) throw std::runtime_error ("Couldn't read yt-dlp output");
        lastOutput = juce::Time::getMillisecondCounterHiRes();
        readUtf8Lines (pending, reinterpret_cast<const char*> (buf), count, false, handleLine);
    }
    readUtf8Lines (pending, nullptr, 0, true, handleLine);

    int exitCode;
    do
    {
        checkDownload();
        exitCode = reproc_wait (proc.get(), pollMs);
    } while (exitCode == REPROC_ETIMEDOUT);
    if (exitCode < 0) throw std::runtime_error ("Couldn't wait for yt-dlp");

    if (exitCode == 101)
        throw std::runtime_error (std::string (songTooLong().what()) + ", and neither are live streams");
    if (exitCode != 0 || !result.file.isAChildOf (folder) || result.file.isSymbolicLink() ||
        !result.file.existsAsFile())
    {
        auto msg = errors.trim();
        if (msg.containsIgnoreCase ("not a bot"))
            msg = "YouTube asked to confirm you're not a bot. Try again later, or download the song and drop the file "
                  "in.";
        else if (msg.containsIgnoreCase ("confirm your age"))
            msg = "This video is age-restricted. Download the song yourself and drop the file in.";
        else if (msg.containsIgnoreCase ("Requested format is not available"))
            msg = "This video has no AAC audio stream. Download the song yourself and drop the file in.";
        else if (msg.isEmpty())
            msg = "yt-dlp failed (exit code " + juce::String (exitCode) + ")";
        throw std::runtime_error (msg.toStdString());
    }
    if (result.title.isEmpty()) result.title = result.file.getFileNameWithoutExtension();
    return result;
}
} // namespace juststem
