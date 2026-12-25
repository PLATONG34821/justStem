# Developing justStem

## Building

### Prerequisites

- **All OSes:** CMake ≥ 3.28, Ninja, GNU Make, a C++20 compiler, and Python 3.12 (for preparing ONNX models;
  `onnxruntime` wheels target 3.12).
- **macOS:** Xcode command-line tools (Apple Silicon `arm64`, macOS 14+ deployment target required by ONNX Runtime).
- **Windows:** Visual Studio 2022 (run commands from a Developer Command Prompt, x64) and MSYS2
  with GNU Make (`pacman -S make`). For an MSYS2 installation outside `C:/msys64`, set `JUSTSTEM_MSYS2_ROOT` in CMake.
- **Linux:** GCC or Clang, `libcurl4-openssl-dev`, and JUCE's system packages (see the apt list in
  [`.github/workflows/build.yml`](../.github/workflows/build.yml)).

CMake downloads and SHA-256-verifies JUCE (`8.0.15`), ONNX Runtime (`1.32.0` on macOS/Linux,
`Microsoft.ML.OnnxRuntime.DirectML 1.24.4` + `Microsoft.AI.DirectML 1.15.4` on Windows), FFmpeg
(`8.1.4`), r8brain-free-src (`6.5`), libebur128 (`1.2.6`), libFLAC (`1.5.0`), libarchive (`3.8.11`),
reproc, Signalsmith Linear (`0.6.4`), Signalsmith Stretch (`1.4.0`), Neargye semver (`1.0.1`), and
CLI11 (`2.7.2`, developer CLI only).
Choose a build directory whose absolute path has no spaces, as required by FFmpeg’s build system.

### 1. Prepare the models

`models/` is git-ignored, so every fresh clone must fetch and prepare the standard model before
building (unless configuring with `-DJUSTSTEM_BUNDLE_MODELS=OFF`):

```sh
python3.12 -m venv .venv
.venv/bin/pip install -r scripts/requirements.txt
scripts/fetch_model.sh fast
.venv/bin/python scripts/prepare_demucs_onnx.py htdemucs_6s_fp16weights.onnx models/htdemucs_6s_opt.onnx
```

Optional models (needed for `midi-selftest`, `--hq` tests, or `-DJUSTSTEM_BUNDLE_MODELS=ALL`):

```sh
# HQ mode (BS-RoFormer 6-stem; weights treated as CC-BY-NC-SA-4.0 — see Third-party licences)
scripts/fetch_model.sh hq
.venv/bin/python scripts/prepare_roformer_onnx.py bs_roformer_sw_6stem_fp16.onnx models/bs_roformer_sw_6stem_opt.onnx

# MIDI (Transkun ONNX + frontend, plus Core ML package on macOS)
scripts/fetch_model.sh midi
```

`scripts/fetch_model.sh` downloads from pinned commits and checks SHA-256 digests. To regenerate the
macOS MIDI Core ML archive from PyTorch (`transkun==2.0.1`, `torch==2.15.0`, `coremltools==9.0`),
see [`scripts/prepare_transkun_coreml.py`](../scripts/prepare_transkun_coreml.py).

### 2. Configure and build

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Useful CMake options:

- `-DJUSTSTEM_BUNDLE_MODELS=FAST|ALL|OFF` (default `FAST`): `FAST` bundles `htdemucs_6s_opt.onnx`
  and downloads HQ/MIDI on first use; `ALL` also bundles the HQ and MIDI models when present; `OFF`
  bundles none.
- `-DJUSTSTEM_INSTALL_PLUGINS=OFF` (default `ON`): leave built bundles in `build/` instead of
  copying them to your user plug-in folders.

Build outputs live in `build/justStem_artefacts/Release/`. When `JUSTSTEM_INSTALL_PLUGINS=ON`:

- **macOS:** VST3 and AU install to `~/Library/Audio/Plug-Ins/` (ad-hoc signed for local use).
- **Linux:** VST3 installs to `~/.vst3/`.
- **Windows:** Copy `build/justStem_artefacts/Release/VST3/justStem.vst3` to
  `C:\Program Files\Common Files\VST3\` (requires administrator rights).

## Testing

Set `JUSTSTEM_DATA_DIR` to an absolute folder so test runs keep songs, models, caches, and
update-check state out of your Music and app data folders (it also disables update checks):

```sh
export JUSTSTEM_DATA_DIR=/tmp/juststem-test

build/juststem_cli_artefacts/Release/juststem_cli analyze-selftest
build/juststem_cli_artefacts/Release/juststem_cli selftest models/htdemucs_6s_opt.onnx 12
build/juststem_cli_artefacts/Release/juststem_cli midi-selftest models
build/juststem_uitest_artefacts/Release/juststem_uitest --offline-checks
build/juststem_uitest_artefacts/Release/juststem_uitest models/htdemucs_6s_opt.onnx --synth /tmp/juststem-uitest
build/juststem_host_test_artefacts/Release/juststem_host_test --vst3 build/justStem_artefacts/Release/VST3/justStem.vst3
pluginval --strictness-level 10 --validate-in-process --validate build/justStem_artefacts/Release/VST3/justStem.vst3
auval -v aufx Ctst Cvtl   # macOS only
```

On headless Linux, wrap GUI tests (`juststem_uitest`, `juststem_host_test`, `pluginval`) with
`xvfb-run -a` (and start `openbox` before `juststem_uitest`, as in `.github/workflows/build.yml`).
Add `--hq` to `juststem_uitest` (or pass a real audio file instead of `--synth`) to test HQ mode.

| Target | What it checks |
|---|---|
| `juststem_cli analyze-selftest` | Resampler accuracy/aliasing, EBU R128 loudness, 24-key detection, tempo (72–174 BPM), beats/bars/chords on a synthetic band (with/without drums), and pitch shifting |
| `juststem_cli selftest` | Separates a synthetic track with the ONNX model and scores each stem (SI-SDR) |
| `juststem_cli midi-selftest` | Transkun semi-CRF decoder, synthetic note transcription (CPU + Core ML on macOS), and MIDI write/read/transpose roundtrips |
| `juststem_uitest --offline-checks` | Model-free regression checks (`info.json` sanitization, `StemPlayer` edge cases, `SongJob::abandon`, state confinement) |
| `juststem_uitest --synth` | Full plug-in UI and audio without a DAW: screenshots, separation, preview audio/transpose, Save all, state save/reload, Thai paths, mid-job close, damaged `info.json` |
| `juststem_host_test --vst3` | JUCE real plug-in host checks: loading, parameter/latency stability, session recall, malformed state, editor open/close |
| `pluginval` | Tracktion `pluginval` at strictness level 10 across macOS, Windows, and Linux |
| `auval` | Apple Audio Unit validation (`aufx Ctst Cvtl`) on macOS |

`juststem_cli` also supports `separate`, `analyze`, `chords`, `midi`, and `import` for testing real
songs or YouTube links from the terminal (see the usage header in [`tools/cli.cpp`](../tools/cli.cpp)).

## Code layout

| Path | Purpose |
|---|---|
| `src/core/` | Separation, DSP, analysis, chords, pitch shifting, and MIDI (`Audio.h`, `Pitch.h`, `Fft.h`, `Dsp.*`, `Resampler.*`, `OrtRuntime.*`, `Separator.*`, `Analysis.*`, `Chords.*`, `PitchShift.*`, `Transcriber.*`, `CoreMLNet.*`). Plain C++ + ONNX Runtime (plus `r8brain`, `libebur128`, Signalsmith), no JUCE. |
| `src/io/` | Audio file I/O and downloads using JUCE (`AudioFiles.*`, `M4aDecoder.*`, `YouTube.*`, `ToolInstaller.*`, `Storage.*`, `UpdateCheck.*`, `AppPaths.h`, `SupportPaths.h`). |
| `src/plugin/` | AudioProcessor, editor, message bridge, background jobs, stem player, transposed drag-export cache, and UI (`PluginProcessor.*`, `PluginEditor.*`, `MessageBridge.h`, `SongJob.*`, `SongResult.*`, `StemPlayer.*`, `TransposedFiles.*`, `Text.h`, `ui/*` including shared `ThemeCore.*`, `ThemeButtons.*`, `Gauge.*`). |
| `tools/` | Developer executables, not shipped (`cli.cpp`, `selftest.cpp`, `uitest.cpp`, `host_test.cpp`, `Check.h`, `UiTest.h`). |
| `scripts/` | Model fetching and ONNX / Core ML preparation (`fetch_model.sh`, `prepare_demucs_onnx.py`, `prepare_roformer_onnx.py`, `prepare_transkun_coreml.py`, `requirements.txt`). |
| `resources/` | Embedded Inter fonts (`fonts/*.ttf`) and font/icon licences (`fonts/OFL-LICENSE.txt`, `icons/PHOSPHOR-LICENSE.txt`). |
| `docs/` | This guide and the README screenshots (`docs/screenshots/*.png`). |
| `cmake/` | Dependency and bundle packaging (`OnnxRuntime.cmake`, `FFmpeg.cmake`, `Archive.cmake`, `Flac.cmake`, `Packaging.cmake`, `SuitePlatform.cmake`, `SuitePackaging.cmake`, `SuiteCli.cmake`, `SuiteSetup.cmake`, `SuiteTargets.cmake`). |
| `.github/` | CI workflows for building, testing, signing/notarizing, packaging, and `justAudio` sync (`build.yml`, `notify-justaudio.yml`). |

## Where files go

| What | macOS | Windows | Linux |
|---|---|---|---|
| Songs & stems (8 FLACs + `info.json` + optional `.mid`, and `transposed (+3)` folders with the files dragged in another key) | `~/Music/justStem/<song title>/` | `%USERPROFILE%\Music\justStem\<song title>\` | `~/Music/justStem/<song title>/` |
| Downloaded HQ & MIDI models | `~/Library/Application Support/justStem/models/` | `%APPDATA%\justStem\models\` | `~/.config/justStem/models/` |
| `yt-dlp` and `Deno` helpers | `~/Library/Application Support/justStem/bin/` | `%APPDATA%\justStem\bin\` | `~/.config/justStem/bin/` |
| Core ML compiled model cache | `~/Library/Application Support/justStem/coreml-cache/` | — | — |
| Temporary YouTube downloads (deleted after decode) | `~/Library/Application Support/justStem/downloads/` | `%APPDATA%\justStem\downloads\` | `~/.config/justStem/downloads/` |
| Update-check cache (`update-check.json`, `update-dismissed.txt`) | `~/Library/Application Support/justStem/` | `%APPDATA%\justStem\` | `~/.config/justStem/` |

- **Environment overrides:** Setting `JUSTSTEM_DATA_DIR` to an absolute path redirects songs to
  `<dir>/Music/justStem/` and all support folders/caches to `<dir>/support/`, and turns off update
  checks. `JUSTSTEM_NO_UPDATE_CHECK=1` disables only the daily GitHub update check.
- **DAW session state:** Each DAW project stores `stateVersion` (`kStateVersion = 1`), the active
  song folder path, `followHost`, `transpose`, `hq`, `midi`, and per-stem `volume`, `mute`, and
  `solo`.
- **Uninstalling:** Removing the plug-in or `.app` leaves saved songs, downloaded models, tools,
  and caches on disk; use the **Storage** panel inside justStem to delete them.

## Under the hood

`Separator` runs 6-stem ONNX models in crossfaded chunks using Core ML on macOS, DirectML on
Windows, or CPU (Linux and GPU fallback). `ToolInstaller` downloads over HTTPS and checks every file
before installing it: the models against SHA-256 digests in the source (`modelAssets`, with the release
each model is in), `yt-dlp` and `Deno` against the checksums published with their releases.

### Audio formats

justStem decodes WAV, AIFF, FLAC, Ogg Vorbis, MP3, and M4A (AAC-LC and HE-AAC, including
YouTube's fragmented MP4 streams). JUCE reads WAV, AIFF, FLAC and Ogg Vorbis. The bundled FFmpeg reads MP3 and M4A.
Encoder delay and padding (`iTunSMPB`, MP4 edit lists, LAME/FFmpeg MP3 tags) are trimmed for
gapless, sample-aligned stems at 44.1 kHz.

Songs are capped at 15 minutes (`maxSongSeconds`); longer files and YouTube videos/live streams are
rejected before decoding or downloading. Because 24-bit FLAC stems and 24-bit WAV exports cannot
exceed full scale, `fitUnderFullScale` lowers all stems together by the same gain whenever any
stem, the instrumental, or the full mix would clip above −0.1 dBFS.

### How chords are found

Chords are analysed from the separated stems (`guitar + piano + other` for harmony, `bass` for the
bass note, `drums` for beats—or harmony + bass when drums are nearly silent; vocals are excluded):

1. **Beats:** A dynamic-programming beat tracker follows the detected tempo.
2. **Per-beat features:** Computes 12-bin chroma energy from the harmony stems and the lowest strong
   note in the bass stem.
3. **Chord matching:** Scores major, minor, `7`, `maj7`, `m7`, `sus2`, `sus4`, and `dim` on all 12
   roots, including slash chords when the bass clearly differs from the root.
4. **Viterbi smoothing:** Prefers holding chords and staying in key; a first pass finds the 4/4 bar
   line (`firstDownbeat`) and a second pass favours chord changes on downbeats.

### How MIDI is made

When **MIDI** is enabled, each pitched stem (`vocals`, `bass`, `guitar`, `piano`, `other` in
`midiStems`) louder than −45 dB RMS is transcribed by
[Transkun](https://github.com/Yujia-Yan/Transkun) (14M parameters, 59 MB) in 16 s segments at 8 s
hops and saved at the song's tempo with note velocities (plus sustain/soft pedals on `piano.mid`).
Transkun runs via DirectML on Windows, a mixed-precision Core ML conversion
(`transkun_piano.mlpackage`, keeping scorer, GELU, convolutions, and norms in fp32) on macOS, or CPU
fallback. If MIDI fails on a stem, the split still succeeds and logs the fallback or error.

### Transpose

Live stem preview uses Signalsmith Stretch (`PitchShifter`) on the pitched stems (`vocals`, `bass`,
`guitar`, `piano`, `other`), leaving `drums` unshifted through a matching delay line so playback
stays aligned with the DAW transport. The vocals go through their own shifter with formant
preservation on (`setPreserveFormants`), so a voice keeps its size at larger shifts; the other
stems, which are chords and bass, go through a second one without it. With non-zero **Transpose**,
**Save all** runs offline `pitchShift` across the 5 pitched stems (three at a time, vocals with formant
preservation, keeping `drums` unshifted) into a new folder as 24-bit WAVs and writes transposed `.mid`
files.

Drag and drop follows the key too: while the song is transposed, `TransposedFiles` (owned by the
processor, asked for by the editor) renders the same files in the background, after a short pause so
stepping through keys only renders the last one. The drag handles are dimmed or crossed out, with a
"preparing" tooltip, until they are ready. The drums are dragged from there too, because all of a key's
files are lowered together when one would clip: the song's own drums could be too loud beside them.

The files wait in a cache, `<song folder>/.transposed (+3)`, deleted once no justStem in the process has
that song at that key. A DAW may go on playing the very file it was given, though, so a file that is
dragged moves to `<song folder>/transposed (+3)` first (`TransposedFiles::keep`) and stays there as long
as the song.

## Third-party licences

- [JUCE](https://juce.com): AGPL-3.0 / commercial
- [ONNX Runtime](https://github.com/microsoft/onnxruntime): MIT
- [Inter](https://rsms.me/inter/) font (embedded UI typeface): SIL Open Font License 1.1 — [`resources/fonts/OFL-LICENSE.txt`](../resources/fonts/OFL-LICENSE.txt)
- [Phosphor Icons](https://phosphoricons.com) (UI icons in `src/plugin/ui/ThemeCore.cpp` and `Theme.cpp`): MIT — [`resources/icons/PHOSPHOR-LICENSE.txt`](../resources/icons/PHOSPHOR-LICENSE.txt)
- [Signalsmith Stretch 1.4.0](https://github.com/Signalsmith-Audio/signalsmith-stretch) & [Signalsmith Linear 0.6.4](https://github.com/Signalsmith-Audio/linear): MIT (`Signalsmith-Stretch-LICENSE.txt` and `Signalsmith-Linear-LICENSE.txt` bundled)
- [FFmpeg](https://ffmpeg.org/): the bundled build uses GPL-3.0-or-later with justStem's AGPL-3.0.
  The exact upstream source archive accompanies releases. [FFmpeg.cmake](../cmake/FFmpeg.cmake)
  pins the archive and records the build configuration.
- [libebur128](https://github.com/jiixyj/libebur128/tree/v1.2.6) (MIT) measures integrated LUFS, sample peak, true peak, and loudness range (`libebur128-LICENSE.txt` bundled; Windows also uses its bundled BSD-licensed queue header, `libebur128-queue-LICENSE.txt`).
- [r8brain-free-src](https://github.com/avaneev/r8brain-free-src/blob/version-6.5/LICENSE) (MIT, `r8brain-LICENSE.txt` bundled).
  Sample rate converter designed by Aleksey Vaneev of Voxengo.
- [libFLAC 1.5.0](https://github.com/xiph/flac/tree/1.5.0): BSD-3-Clause (`FLAC-LICENSE.txt` bundled)
- [libarchive 3.8.11](https://github.com/libarchive/libarchive/tree/v3.8.11): BSD-2-Clause (`libarchive-LICENSE.txt` bundled; Windows builds without system zlib also bundle [zlib 1.3.2](https://github.com/madler/zlib/tree/v1.3.2), zlib license, `zlib-LICENSE.txt`)
- [reproc](https://github.com/DaanDeMeyer/reproc): MIT (`reproc-LICENSE.txt` bundled)
- [Neargye semver 1.0.1](https://github.com/Neargye/semver/tree/v1.0.1): MIT (`Neargye-semver-LICENSE.txt` bundled)
- [CLI11 2.7.2](https://github.com/CLIUtils/CLI11/tree/v2.7.2): BSD-3-Clause (developer `juststem_cli` only, not shipped)
- [DirectML](https://github.com/microsoft/DirectML) (Windows builds only): Microsoft Software License Terms (`DirectML.dll`)
- [HT-Demucs](https://github.com/facebookresearch/demucs) / [StemSplitio ONNX export](https://huggingface.co/StemSplitio/htdemucs-6s-onnx): MIT
- BS-RoFormer SW 6-stem ([elicwhite ONNX export](https://huggingface.co/elicwhite/bs-roformer-sw-6stem-onnx), MIT code): weights have no stated licence (originally rehosted as `jarredou/BS-ROFO-SW-Fixed`, `license: unknown`, now deleted); justStem treats the weights as CC-BY-NC-SA-4.0 (non-commercial use only).
- [Transkun](https://github.com/Yujia-Yan/Transkun) & [TuesdayCrowd ONNX export](https://huggingface.co/TuesdayCrowd/transkun-onnx): MIT (weights trained on the non-commercial MAESTRO dataset, CC-BY-NC-SA-4.0)
- [yt-dlp](https://github.com/yt-dlp/yt-dlp) (Unlicense) and [Deno](https://deno.com) (MIT): downloaded on demand at runtime, not bundled.

## Shared files

Common suite files (such as `MessageBridge.h`, `UpdateCheck.*`, `SupportPaths.h`, `ThemeCore.*`,
`ThemeButtons.*`, `Gauge.*`, `tools/Check.h`, `tools/UiTest.h`, `tools/host_test.cpp`,
`cmake/SuitePlatform.cmake`, `cmake/SuiteSetup.cmake`, `cmake/SuiteTargets.cmake`,
`cmake/SuitePackaging.cmake`, `cmake/SuiteCli.cmake`, `.editorconfig`, `.clang-format`, and
`.github/workflows/notify-justaudio.yml`) come from
[`justAudio/shared/`](https://github.com/PLATONG34821/justAudio/tree/main/shared). Edit the
canonical copy there, run `python3 shared/sync.py` from `justAudio`, and verify with
`python3 shared/sync.py --check` before committing. See
[`justAudio/CONVENTIONS.md`](https://github.com/PLATONG34821/justAudio/blob/main/CONVENTIONS.md) for
naming, plug-in IDs, and saved-state rules.
