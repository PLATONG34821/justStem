#include "ToolInstaller.h"
#include "../core/Separator.h"
#include "../core/Transcriber.h"

#include <juce_cryptography/juce_cryptography.h>

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#if !JUCE_WINDOWS
#include <locale.h>
#endif

namespace juststem
{
namespace
{
std::unique_ptr<juce::InputStream> openHttpsGet (const juce::URL& initialUrl, int& outStatus,
                                                 const std::atomic<bool>& cancel)
{
    juce::URL current = initialUrl;
    for (int hop = 0; hop < 6; ++hop)
    {
        if (cancel.load()) throw std::runtime_error ("cancelled");
        if (!current.toString (false).startsWithIgnoreCase ("https://"))
            throw std::runtime_error ("Refusing insecure non-HTTPS URL");
        juce::StringPairArray headers;
        int status = 0;
        auto stream = current.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                     .withConnectionTimeoutMs (20000)
                                                     .withNumRedirectsToFollow (0)
                                                     .withResponseHeaders (&headers)
                                                     .withStatusCode (&status));
        if (status >= 300 && status < 400)
        {
            const juce::String rawLoc = headers.getValue ("Location", {});
            juce::String loc = rawLoc;
            if (loc.isEmpty()) break;
            if (loc.startsWith ("/"))
            {
                const auto full = current.toString (false);
                const auto schemeEnd = full.indexOf ("://");
                const auto slash = full.indexOf (schemeEnd + 3, "/");
                const auto origin = slash >= 0 ? full.substring (0, slash) : full;
                loc = origin + loc;
            }
            if (!loc.startsWithIgnoreCase ("https://"))
                throw std::runtime_error ("Refusing HTTPS-to-HTTP redirect");
            current = juce::URL (loc);
            continue;
        }
        outStatus = status;
        return stream;
    }
    outStatus = 0;
    return nullptr;
}

juce::String resolveGitHubLatestDownloadBase (const juce::String& repo, const std::atomic<bool>& cancel)
{
    if (cancel.load()) throw std::runtime_error ("cancelled");
    const juce::URL latestUrl ("https://github.com/" + repo + "/releases/latest");
    juce::StringPairArray headers;
    int status = 0;
    (void) latestUrl.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                            .withConnectionTimeoutMs (15000)
                                            .withNumRedirectsToFollow (0)
                                            .withResponseHeaders (&headers)
                                            .withStatusCode (&status));
    const juce::String loc = headers.getValue ("Location", {});
    if ((status >= 300 && status < 400) && loc.startsWithIgnoreCase ("https://github.com/" + repo + "/releases/tag/"))
    {
        const auto tag = loc.fromFirstOccurrenceOf ("/releases/tag/", false, false).upToFirstOccurrenceOf ("?", false, false);
        if (tag.isNotEmpty() && !tag.containsAnyOf ("/\\"))
            return "https://github.com/" + repo + "/releases/download/" + tag + "/";
    }
    return "https://github.com/" + repo + "/releases/latest/download/";
}

void download (const juce::URL& url, const juce::File& dest, const juce::String& step, const ProgressCallback& progress,
               const std::atomic<bool>& cancel)
{
    int status = 0;
    auto stream = openHttpsGet (url, status, cancel);
    if (stream == nullptr || status != 200)
        throw std::runtime_error (
            (status == 0 ? "Can't connect to " + url.getDomain() + " (check your internet connection)"
                         : "Download failed (HTTP " + juce::String (status) + "): " + url.toString (false))
                .toStdString());

    dest.deleteFile();
    juce::FileOutputStream out (dest);
    if (!out.openedOk()) throw std::runtime_error ("Can't write " + dest.getFullPathName().toStdString());

    const auto total = stream->getTotalLength();
    juce::HeapBlock<char> buf (1 << 16);
    juce::int64 done = 0;
    for (int n; (n = stream->read (buf.get(), 1 << 16)) > 0;)
    {
        if (cancel.load()) throw std::runtime_error ("cancelled");
        if (!out.write (buf.get(), (size_t) n))
            throw std::runtime_error ("Write failed (disk full?): " + dest.getFullPathName().toStdString());
        done += n;
        if (progress) progress (step, total > 0 ? (double) done / (double) total : -1.0);
    }
    out.flush();
    if (out.getStatus().failed())
        throw std::runtime_error ("Write failed: " + out.getStatus().getErrorMessage().toStdString());
    if (done == 0 || (total > 0 && done != total))
        throw std::runtime_error (
            "Download interrupted (" + juce::File::descriptionOfSizeInBytes (done).toStdString() +
            (total > 0 ? " of " + juce::File::descriptionOfSizeInBytes (total).toStdString() : "") + ")");
}

/** Throws unless the file's SHA-256 is `expected`. `name` is what the error calls it. */
void verifyDigest (const juce::File& file, const juce::String& expected, const juce::String& name)
{
    juce::FileInputStream in (file);
    if (in.openedOk())
    {
        juce::BufferedInputStream buffered (in, 65536);
        if (juce::SHA256 (buffered).toHexString().equalsIgnoreCase (expected)) return;
    }
    throw std::runtime_error (name.toStdString() + " checksum mismatch, download discarded");
}

/** Throws unless the file's SHA-256 matches the entry for `name` in the checksum file at `sumsUrl`. */
void verifyChecksum (const juce::File& file, const juce::URL& sumsUrl, const juce::String& name,
                     const std::atomic<bool>& cancel)
{
    int status = 0;
    auto stream = openHttpsGet (sumsUrl, status, cancel);
    juce::String text;
    if (stream != nullptr && status == 200)
    {
        juce::MemoryOutputStream body;
        char buf[4096];
        constexpr std::size_t maxSumsBytes = 1024 * 1024;
        for (int n; (n = stream->read (buf, (int) sizeof (buf))) > 0;)
        {
            if (cancel.load()) throw std::runtime_error ("cancelled");
            body.write (buf, (std::size_t) n);
            if (body.getDataSize() > maxSumsBytes) break;
        }
        if (body.getDataSize() <= maxSumsBytes) text = body.toUTF8();
    }
    const auto expected = findSha256InSums (text, name);
    if (expected.isEmpty()) throw std::runtime_error ("Couldn't fetch checksums for " + name.toStdString());
    verifyDigest (file, expected, name);
}

/** A model on justStem's GitHub: its file, the release that has it, its SHA-256 and what the download shows. */
struct ModelAsset
{
    std::string_view file;
    const char* release;
    const char* sha256;
    const char* step;
};

constexpr ModelAsset modelAssets[]{
    { model::fast.fileName, "models-stem", "39223515ea0e9cb30d4fa0f52a32f8bcc06c2e8e4f12f09bf74c88c2c3a3009b",
      "Downloading AI model" },
    { model::hq.fileName, "models-stem", "b9e29f64ae4e0435a1457b996290f972cca6059f1009b86de417fadce37ff1d6",
      "Downloading HQ AI model" },
    { model::midiModelFile, "models-midi", "6d6960ecbce5c3d51051ebc1ebdeec4d3018ea6cfd360fb1ae96359aa7a075a3",
      "Downloading MIDI model" },
    { model::midiFrontEndFile, "models-midi", "5dc0b29fa86b7d57934a17f63abd746094a0923aba1c5407cf88a5a6744dedfc",
      "Downloading MIDI model" },
    { model::midiHeadsFile, "models-midi", "f609f53fbb4df0a2165f941aff1d5a1c1063ba40aaa699365448dca5d9f3544d",
      "Downloading MIDI model" },
    { model::midiCoreMLDownload, "models-midi", "66b50c2c5f6229d366fb3411c0bc71890c5470e49eb48a256213e135cc9f0f5f",
      "Downloading MIDI model" },
};

/** Downloads the model file `name` (one of modelAssets) into `dest` and checks it. */
void downloadModel (const juce::String& name, const juce::File& dest, const ProgressCallback& progress,
                    const std::atomic<bool>& cancel)
{
    const auto* asset = std::find_if (std::begin (modelAssets), std::end (modelAssets),
                                      [file = name.toStdString()] (const ModelAsset& m) { return m.file == file; });
    if (asset == std::end (modelAssets)) throw std::runtime_error ("justStem has no model " + name.toStdString());
    download (juce::URL ("https://github.com/PLATONG34821/justStem/releases/download/" + juce::String (asset->release) +
                         "/" + name),
              dest, asset->step, progress, cancel);
    verifyDigest (dest, asset->sha256, name);
}

/** The official release files for this OS and CPU. */
struct Platform
{
    const char* ytDlpAsset; // in https://github.com/yt-dlp/yt-dlp/releases
    const char* denoTriple; // deno-<triple>.zip in https://github.com/denoland/deno/releases
    const char* exeSuffix;
};

constexpr Platform platform =
#if JUCE_MAC
    { "yt-dlp_macos", "aarch64-apple-darwin", "" };
#elif JUCE_WINDOWS && JUCE_ARM
    { "yt-dlp_arm64.exe", "aarch64-pc-windows-msvc", ".exe" };
#elif JUCE_WINDOWS
    { "yt-dlp.exe", "x86_64-pc-windows-msvc", ".exe" };
#elif JUCE_ARM
    { "yt-dlp_linux_aarch64", "aarch64-unknown-linux-gnu", "" };
#else
    { "yt-dlp_linux", "x86_64-unknown-linux-gnu", "" };
#endif

/** A small file holding the time a tool was last installed or updated. */
struct Stamp
{
    juce::File file;
    bool olderThanDays (int days) const
    {
        return juce::Time::currentTimeMillis() - file.loadFileAsString().getLargeIntValue() >
               (juce::int64) days * 24 * 3600 * 1000;
    }
    void touch() const { file.replaceWithText (juce::String (juce::Time::currentTimeMillis())); }
};

/** A temporary file or folder next to `exe`, of its own: plug-ins installing at the same time don't
    share (and delete) each other's downloads. */
juce::File scratchFor (const juce::File& exe, const char* suffix)
{
    return exe.getSiblingFile (exe.getFileNameWithoutExtension() + "-" + juce::Uuid().toString() + suffix);
}

/** Rename `from` onto `to` without unlinking `to` first (unlike File::moveFileTo), so an existing
    working tool survives if replacement fails. */
bool replaceFileAtomically (const juce::File& from, const juce::File& to)
{
    auto path = [] (const juce::File& f)
    {
        const auto s = f.getFullPathName().toStdString();
        return std::filesystem::path (std::u8string (s.begin(), s.end()));
    };
    std::error_code ec;
    std::filesystem::rename (path (from), path (to), ec);
    return !ec;
}
} // namespace

juce::String findSha256InSums (const juce::String& sumsText, const juce::String& fileName)
{
    // Checksum files are "<hash>  <name>" (or "<hash> *<name>", "<hash>\t<name>"), or "<hash>" alone for a single file.
    // Deno's Windows files are PowerShell's Get-FileHash list instead: "Hash : <HEX>" and "Path : C:\...\<name>".
    const auto lines = juce::StringArray::fromLines (sumsText.trim());
    const auto isHex64 = [] (const juce::String& s)
    { return s.length() == 64 && s.containsOnly ("0123456789abcdefABCDEF"); };
    juce::String expected, listHash, listPath;
    for (const auto& raw : lines)
    {
        const auto line = raw.trim();
        const auto key = line.upToFirstOccurrenceOf (":", false, false).trim();
        const auto value = line.fromFirstOccurrenceOf (":", false, false).trim();
        if (key.equalsIgnoreCase ("Hash") && isHex64 (value))
        {
            listHash = value;
            continue;
        }
        if (key.equalsIgnoreCase ("Path"))
        {
            listPath = value.fromLastOccurrenceOf ("\\", false, false).fromLastOccurrenceOf ("/", false, false);
            continue;
        }
        const auto token = line.upToFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf ("\t", false, false);
        if (!isHex64 (token)) continue;
        const auto rest = line.substring (token.length()).trimCharactersAtStart (" \t*");
        const auto name = rest.startsWith ("./") ? rest.substring (2) : rest;
        if ((lines.size() == 1 && rest.isEmpty()) || name == fileName) expected = token;
    }
    if (expected.isEmpty() && listHash.isNotEmpty() && listPath == fileName) expected = listHash;
    return expected;
}

void extractZipSafe (const juce::File& zipFile, const juce::File& destDir, const juce::String& singleEntryName,
                     juce::int64 maxUncompressedBytes, int maxEntries)
{
#if !JUCE_WINDOWS
    // libarchive decodes ZIP names through the calling thread's locale.
    // A plug-in must not change its host's process-wide locale.
    struct ZipLocale
    {
        locale_t utf8 = newlocale (LC_CTYPE_MASK, "C.UTF-8", nullptr);
        locale_t previous = nullptr;
        ~ZipLocale()
        {
            if (previous != nullptr) uselocale (previous);
            if (utf8 != nullptr) freelocale (utf8);
        }
    } locale;
    if (locale.utf8 == nullptr) locale.utf8 = newlocale (LC_CTYPE_MASK, "en_US.UTF-8", nullptr);
    if (locale.utf8 == nullptr || (locale.previous = uselocale (locale.utf8)) == nullptr)
        throw std::runtime_error ("Couldn't select UTF-8 for archive entry names");
#endif
    std::unique_ptr<archive, decltype (&archive_read_free)> reader (archive_read_new(), archive_read_free);
    if (!reader || maxUncompressedBytes < 0 || !destDir.isDirectory() || destDir.isSymbolicLink())
        throw std::runtime_error ("Invalid archive extraction destination or limits");

    auto requireOk = [&] (int status)
    {
        if (status != ARCHIVE_OK)
        {
            const auto* message = archive_error_string (reader.get());
            throw std::runtime_error (message != nullptr ? message : "Couldn't read ZIP archive");
        }
    };
    requireOk (archive_read_support_format_zip_seekable (reader.get()));
    const auto path = zipFile.getFullPathName();
#if JUCE_WINDOWS
    requireOk (archive_read_open_filename_w (reader.get(), path.toWideCharPointer(), 64 * 1024));
#else
    requireOk (archive_read_open_filename (reader.get(), path.toRawUTF8(), 64 * 1024));
#endif

    juce::int64 declared = 0, written = 0;
    int entries = 0;
    bool found = false;
    for (archive_entry* entry = nullptr;;)
    {
        const auto status = archive_read_next_header (reader.get(), &entry);
        if (status == ARCHIVE_EOF) break;
        requireOk (status);
        if (++entries > maxEntries) throw std::runtime_error ("Archive has too many entries");

        const auto* name = archive_entry_pathname_utf8 (entry);
        if (name == nullptr) throw std::runtime_error ("Invalid archive entry encoding");
        const auto rel = juce::String::fromUTF8 (name).replaceCharacter ('\\', '/');
        if (singleEntryName.isNotEmpty() && rel != singleEntryName) continue;
        const bool isDir = archive_entry_filetype (entry) == AE_IFDIR;
        const auto size = archive_entry_size (entry);
        if ((!isDir && archive_entry_filetype (entry) != AE_IFREG) || archive_entry_hardlink (entry))
            throw std::runtime_error ("Refusing special entry inside archive");
        if (!archive_entry_size_is_set (entry) || size < 0 || size > maxUncompressedBytes - declared)
            throw std::runtime_error ("Archive exceeds maximum uncompressed size");
        declared += size;

        const auto parts = juce::StringArray::fromTokens (rel.trimCharactersAtEnd ("/"), "/", "");
        if (rel.startsWith ("/") || rel.contains (":") || parts.isEmpty() || parts.contains ({})
            || parts.contains (".") || parts.contains (".."))
            throw std::runtime_error ("Archive entry has invalid path");
        auto target = destDir;
        for (int i = 0; i < parts.size(); ++i)
        {
            target = target.getChildFile (parts[i]);
            if (target.isSymbolicLink() || !target.isAChildOf (destDir))
                throw std::runtime_error ("Archive unpacked unsafe path");
            if ((isDir || i + 1 < parts.size()) && !target.createDirectory())
                throw std::runtime_error ("Couldn't create archive directory");
        }
        if (isDir) continue;
        if (target.exists()) throw std::runtime_error ("Duplicate or existing archive entry");
        juce::TemporaryFile temp (target);
        {
            juce::FileOutputStream out (temp.getFile());
            if (!out.openedOk()) throw std::runtime_error ("Couldn't write archive entry");
            for (juce::int64 offset = 0;;)
            {
                const void* block = nullptr;
                std::size_t bytes = 0;
                la_int64_t position = 0;
                const auto read = archive_read_data_block (reader.get(), &block, &bytes, &position);
                if (read == ARCHIVE_EOF) break;
                requireOk (read);
                if (position != offset || bytes > static_cast<std::uint64_t> (maxUncompressedBytes - written))
                    throw std::runtime_error ("Archive exceeds maximum uncompressed size");
                if (!out.write (block, bytes)) throw std::runtime_error ("Couldn't write archive entry");
                offset += bytes;
                written += bytes;
            }
            out.flush();
            if (out.getStatus().failed()) throw std::runtime_error ("Couldn't write archive entry");
        }
        if (target.exists() || target.isSymbolicLink() || !temp.overwriteTargetFileWithTemporary())
            throw std::runtime_error ("Couldn't install archive entry");
        found = true;
    }
    if (entries == 0 || (singleEntryName.isNotEmpty() && !found))
        throw std::runtime_error ("Missing entry in archive");
}

juce::File ensureYtDlp (const ProgressCallback& progress, const std::atomic<bool>& cancel)
{
    const juce::String binary = platform.ytDlpAsset;
    const auto exe = paths::tools().getChildFile (juce::String ("yt-dlp") + platform.exeSuffix);
    const Stamp stamp{ paths::tools().getChildFile ("yt-dlp.lastupdate") };

    if (!exe.existsAsFile())
    {
        const juce::String release = resolveGitHubLatestDownloadBase ("yt-dlp/yt-dlp", cancel);
        const auto tmp = scratchFor (exe, ".part");
        const juce::ScopeGuard deleteTmp{ [&tmp] { tmp.deleteFile(); } };
        download (juce::URL (release + binary), tmp, "Downloading yt-dlp", progress, cancel);
        verifyChecksum (tmp, juce::URL (release + "SHA2-256SUMS"), binary, cancel);
        tmp.setExecutePermission (true);
        // Another plug-in may have installed it meanwhile (and, on Windows, be running it).
        if (!replaceFileAtomically (tmp, exe) && !exe.existsAsFile())
            throw std::runtime_error ("Can't install yt-dlp");
        stamp.touch();
    }
    else if (stamp.olderThanDays (1))
    {
        // YouTube changes often. yt-dlp's own updater verifies its signatures.
        if (progress) progress ("Updating yt-dlp", -1.0);
        juce::ChildProcess p;
        bool finished = false;
        // Pass 0 streamFlags so yt-dlp output never fills and blocks an undrained pipe.
        if (p.start (juce::StringArray{ exe.getFullPathName(), "--ignore-config", "-U" }, 0))
            for (const auto end = juce::Time::getMillisecondCounterHiRes() + 120000.0;
                 !(finished = p.waitForProcessToFinish (50));)
            {
                if (cancel.load())
                {
                    p.kill();
                    throw std::runtime_error ("cancelled");
                } // the update is tried again next time
                if (juce::Time::getMillisecondCounterHiRes() > end)
                {
                    p.kill();
                    break;
                }
            }
        if (finished) stamp.touch();
    }
    return exe;
}

juce::File ensureDeno (const ProgressCallback& progress, const std::atomic<bool>& cancel)
{
    const juce::String zipName = juce::String ("deno-") + platform.denoTriple + ".zip";
    const juce::String exeName = juce::String ("deno") + platform.exeSuffix;
    const auto exe = paths::tools().getChildFile (exeName);
    const Stamp stamp{ paths::tools().getChildFile ("deno.lastupdate") };
    if (exe.existsAsFile() && !stamp.olderThanDays (30)) return exe;

    const auto zip = scratchFor (exe, ".zip.part");
    const auto unpackDir = scratchFor (exe, ".unpack");
    const juce::ScopeGuard cleanup{ [&]
                                    {
                                        zip.deleteFile();
                                        unpackDir.deleteRecursively();
                                    } };
    try
    {
        const juce::String release = resolveGitHubLatestDownloadBase ("denoland/deno", cancel);
        download (juce::URL (release + zipName), zip, "Downloading Deno", progress, cancel);
        verifyChecksum (zip, juce::URL (release + zipName + ".sha256sum"), zipName, cancel);

        unpackDir.deleteRecursively();
        unpackDir.createDirectory();
        extractZipSafe (zip, unpackDir, exeName);
        const auto unpacked = unpackDir.getChildFile (exeName);
        if (unpacked.isSymbolicLink() || !unpacked.existsAsFile())
            throw std::runtime_error ("Couldn't unpack Deno");
        unpacked.setExecutePermission (true);
        if (!replaceFileAtomically (unpacked, exe)) throw std::runtime_error ("Can't install Deno");
        stamp.touch();
    }
    catch (const std::exception&)
    {
        if (!cancel.load() && exe.existsAsFile()) return exe; // an update failed, but the installed copy still works
        throw;
    }
    return exe;
}

juce::File ensureModel (const juce::File& dest, const ProgressCallback& progress, const std::atomic<bool>& cancel)
{
    if (dest.existsAsFile()) return dest;
    dest.getParentDirectory().createDirectory();
    const auto tmp = scratchFor (dest, ".part");
    const juce::ScopeGuard deleteTmp{ [&tmp] { tmp.deleteFile(); } };
    downloadModel (dest.getFileName(), tmp, progress, cancel);
    // Another plug-in may have finished installing the same model meanwhile.
    if (!replaceFileAtomically (tmp, dest) && !dest.existsAsFile())
        throw std::runtime_error ("Can't install " + dest.getFileName().toStdString());
    return dest;
}

juce::File ensureModelFolder (const juce::File& dest, const ProgressCallback& progress, const std::atomic<bool>& cancel)
{
    if (dest.isDirectory()) return dest;
    const auto zip = scratchFor (dest, ".zip.part");
    const auto unpackDir = scratchFor (dest, ".unpack");
    const juce::ScopeGuard cleanup{ [&]
                                    {
                                        zip.deleteFile();
                                        unpackDir.deleteRecursively();
                                    } };
    unpackDir.createDirectory(); // and paths::models(), where the zip goes too
    downloadModel (dest.getFileName() + ".zip", zip, progress, cancel);
    extractZipSafe (zip, unpackDir);
    const auto unpacked = unpackDir.getChildFile (dest.getFileName());
    if (!unpacked.isDirectory()) throw std::runtime_error ("Couldn't unpack " + dest.getFileName().toStdString());
    // Another plug-in may have finished installing the same model meanwhile.
    if (!unpacked.moveFileTo (dest) && !dest.isDirectory())
        throw std::runtime_error ("Can't install " + dest.getFileName().toStdString());
    return dest;
}
} // namespace juststem
