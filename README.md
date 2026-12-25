# justStem

justStem is an open-source VST3 / AU plug-in and Standalone app that splits any song into six
stems (**vocals, drums, bass, guitar, piano, and other**), plus an instrumental and full mix. It
also detects **key, tempo, loudness, and bar-by-bar chords**, and can transcribe **vocals, bass,
guitar, piano, and other to MIDI**. Load an audio file or paste a YouTube link—all AI processing
runs locally on your computer and nothing is uploaded.

<p align="center"><img src="docs/screenshots/stems.png" width="600" alt="justStem with a song split into six stems"></p>

justStem is part of the **just** family ([justAudio](https://github.com/PLATONG34821/justAudio))
alongside [justComp](https://github.com/PLATONG34821/justComp) and
[justEq](https://github.com/PLATONG34821/justEq). In your DAW, all three are listed under **just**.

## Features

- **Six stems + mixes:** Vocals, Drums, Bass, Guitar, Piano, and Other, plus Instrumental and Full
  Mix, stored as lossless 24-bit FLAC files to drag onto DAW tracks (**Save all** exports 24-bit WAVs).
- **Key, tempo, and loudness:** Detects musical key (with Camelot code), BPM, and integrated loudness (LUFS).
- **Bar-by-bar chords:** Displays chords bar by bar with a copyable chart; click any bar to jump there.
- **MIDI transcription:** Turn on **MIDI** to generate note files (with velocity, plus sustain and
  soft pedals on piano) for Vocals, Bass, Guitar, Piano, and Other at the song's tempo.
- **Transpose (±11 semitones):** Shifts chords and live stem preview in real time (vocals keep their
  timbre, drums stay unshifted); **Save all** and drag-and-drop give pitch-shifted stems and MIDI.
- **Stem preview & DAW sync:** Mute, solo, and adjust volume per stem, with **Follow DAW** to lock
  playback to your DAW's transport.
- **Fast & HQ modes:** Built-in HT-Demucs fast model works offline out of the box; **HQ** mode
  (BS-RoFormer) gives cleaner separation at slower speed.

| Start | Splitting | Chords |
|:---:|:---:|:---:|
| <img src="docs/screenshots/start.png" width="260" alt="Start screen: paste a link or choose a file"> | <img src="docs/screenshots/splitting.png" width="260" alt="Splitting, with progress and log"> | <img src="docs/screenshots/chords.png" width="260" alt="Chords, transposed up 2 semitones"> |
| **New song** | **Storage** | **Stems** |
| <img src="docs/screenshots/new-song.png" width="260" alt="Starting a new song"> | <img src="docs/screenshots/storage.png" width="260" alt="Storage panel"> | <img src="docs/screenshots/stems.png" width="260" alt="Stems with mute, solo, and volume"> |

## Install

Download the latest release (`0.1.0`) from
[Releases](https://github.com/PLATONG34821/justStem/releases) (VST3, AU on macOS, and Standalone),
install it, and rescan plug-ins in your DAW.

- **macOS (`.pkg` installer, recommended):** Open `justStem-<version>-macOS.pkg` to install the
  VST3 and AU plug-ins (and optionally the Standalone app) for all users or your account only. If a
  build is not notarized, macOS blocks it on first open—go to **System Settings → Privacy &
  Security** and click **Open Anyway**.
- **Manual install (zips):** Unzip and copy the bundle (or run the Standalone app):

| OS | Format / File | Install path |
|---|---|---|
| **macOS** | `justStem.vst3` (VST3), `justStem.component` (AU: Logic, GarageBand), `justStem.app` (Standalone) | `~/Library/Audio/Plug-Ins/VST3/`, `~/Library/Audio/Plug-Ins/Components/`, `/Applications/` |
| **Windows** | `justStem.vst3` (VST3), `justStem/justStem.exe` (Standalone) | `C:\Program Files\Common Files\VST3\`, unzip Standalone anywhere and run |
| **Linux** | `justStem.vst3` (VST3), `justStem/justStem` (Standalone) | `~/.vst3/`, unzip Standalone anywhere and run |

**Verify downloads:** Each release includes a `SHA256SUMS` file. Put it beside the installer or
zip and run `shasum -a 256 -c --ignore-missing SHA256SUMS` (macOS) or
`sha256sum -c --ignore-missing SHA256SUMS` (Linux) to confirm `OK`, or compare
`(Get-FileHash <zip>).Hash` in PowerShell on Windows.

**macOS manual zip note:** If an ad-hoc-signed zip build is quarantined, clear the quarantine attribute once after copying:

```sh
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/justStem.vst3 ~/Library/Audio/Plug-Ins/Components/justStem.component /Applications/justStem.app
```

**Built-in vs. on-demand models:** The standard HT-Demucs model is built in so splitting works
offline right away. The first time you enable **HQ** or **MIDI**, justStem downloads that model
from GitHub Releases and verifies its pinned SHA-256 checksum.

**Updates:** justStem checks GitHub once a day for a newer release (downloading only the latest
version tag; nothing about you or your songs is sent). Set `JUSTSTEM_NO_UPDATE_CHECK=1` to disable it.

## Supported and tested

| Platform | Formats | Tested / CI |
|---|---|---|
| **macOS** (macOS 14+, Apple Silicon) | VST3, AU, Standalone (Core ML GPU) | Builds, unit/UI/host tests, `pluginval` (strictness 10), and `auval` on macOS 15 (CI) |
| **Windows** (Windows 10 1903+, x64) | VST3, Standalone (DirectML GPU or CPU) | Builds, unit/UI/host tests, and `pluginval` (strictness 10) on Windows Server 2022 (CI) |
| **Linux** (x64, glibc) | VST3, Standalone (CPU) | Builds, unit/UI/host tests, and `pluginval` (strictness 10) on Ubuntu 24.04 (CI) |

Intel Macs are not supported. Tried justStem in another DAW or OS? Share how it went in
[Issues](https://github.com/PLATONG34821/justStem/issues).

## How to use

1. **Load a song** (up to 15 minutes): paste a YouTube link (use **Paste** if your DAW blocks
   ⌘V / Ctrl+V), click **Choose file**, or drop an audio file onto the window. Turn on **HQ** or
   **MIDI** if you want them, then click **Split**.
2. **Play and mix stems:** Mute, solo, or set the volume of each stem, and turn on **Follow DAW**
   to sync playback with your DAW's transport.
3. **Check chords and transpose:** Read the current and upcoming chords, click any bar to jump
   there, and use **−** / **+** to transpose up to ±11 semitones.
4. **Export to your DAW:** Drag a stem's `⠿` handle onto a DAW audio track, or its piano-keys
   handle onto a MIDI track. Click **Save all** to export 24-bit WAVs and MIDI to a folder.
5. **Manage disk space:** Open **Storage** (top right) to see and delete saved songs, downloaded
   models, or caches.

**Quick tips:**
- **First-run Core ML compile (macOS):** Core ML compiles each separation model on its first run
  (~35 s for standard, ~2.5 min for HQ) and caches it so later loads are fast.
- **HQ & MIDI downloads:** Both download on demand with pinned SHA-256 checks. If you are offline
  when **MIDI** is turned on, the stems still split without MIDI.
- **Drag-to-DAW follows Transpose:** With **Transpose** on, the drag handles hand your DAW
  pitch-shifted WAVs and shifted MIDI (made in the background; the handles wait with a "preparing"
  tooltip until they're ready). Drums keep their pitch. The files you drag stay in the song's folder, in
  `transposed (+2)` for example, as your project plays them from there. **Save all** exports the same
  files to a folder.
- **YouTube helpers:** Pasting a YouTube link automatically downloads `yt-dlp` and `Deno` on first
  use and verifies their SHA-256 checksums before fetching audio.

## Contributing

Bug reports, ideas, and pull requests are welcome.

- **Report a bug:** Open an [issue](https://github.com/PLATONG34821/justStem/issues) with your OS,
  DAW, justStem version (top right of **Storage**), steps to reproduce, and the plug-in log.
- **Security issues:** See [SECURITY.md](https://github.com/PLATONG34821/justAudio/blob/main/SECURITY.md)
  to report vulnerabilities privately.
- **Change the code:** Fork, create a branch, build and test using
  [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md), and follow the suite guidelines in
  [justAudio CONTRIBUTING.md](https://github.com/PLATONG34821/justAudio/blob/main/CONTRIBUTING.md).

## License

justStem is licensed under the GNU AGPL-3.0 (see [LICENSE](LICENSE)). Third-party licences and
model notices are listed in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md#third-party-licences).

- **HQ model (BS-RoFormer):** The weights have no stated licence; justStem treats them as
  CC-BY-NC-SA-4.0, so **HQ** mode is for non-commercial use only.
- **MIDI model (Transkun):** MIT-licensed code and package, trained on the non-commercial MAESTRO
  dataset—check that before commercial MIDI use.

The song in the screenshots is a synthetic demo. Only process music you have the rights to use;
downloading from YouTube may violate YouTube's terms of service.
