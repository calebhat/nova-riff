# NOVA Riff

**NOVA Riff** (`calebhat/nova-riff`) is an MIT-licensed, real-time 3D guitar and bass note highway, sub-12 ms dry DI pitch/chord analysis & loop-comping engine, and zero-latency **CLAP** DAW companion plugin (`NOVARiff.clap`) for Linux studios.

Drop `NOVARiff.clap` into Slot 0 of a guitar or bass track (right before your amp sim), hit Play or Loop in Bitwig Studio, Reaper, or Ardour, and NOVA Riff locks its 120+ fps 3D fretboard highway to your DAW's exact PPQ timeline, grades every note and chord in real time, and stitches your cleanest bars across loop passes into a click-free 48 kHz / 24-bit comp WAV.

![NOVA Riff 3D Guitar Highway](docs/nova-riff-preview.png)

---

## Highlights

- **Zero-Latency `NOVARiff.clap` Bridge (`io.github.calebhat.nova-riff`)**
  - **0 samples** added latency and **exact `0.0` bit-transparent** dry DI pass-through (stereo & mono).
  - Implements CLAP 1.2 extensions: `clap.audio-ports`, `clap.audio-ports-config`, `clap.note-ports`, `clap.latency`, `clap.state`, `clap.gui`, `clap.params`, `clap.remote-controls/2`, `clap.track-info/1`, `clap.transport-control`, and `clap.project-location`.
  - **Zero-Alloc Bass/Guitar MPE Articulation Controller**: Real-time 20–50 ms articulation micro-classifier tagging `finger`, `slap`, `pop`, `palm_mute`, `slide`, and `natural_harmonic` events with zero audio-thread heap allocations.
  - Lock-free real-time audio-thread seqlock publishing DAW PPQ position, BPM, loop bounds, play/loop/record flags, and a 262,144-sample (`~5.46 s @ 48 kHz`) raw channel-0 dry DI ringbuffer to `/dev/shm/nova-riff-sync` with zero heap allocations, zero locks, and zero kernel syscalls (`CLOCK_MONOTONIC` vDSO).
  - **Project-Embedded Charts (`clap.state`)**: Persists `nova.riff.chart.v1` guided charts, difficulty settings, and bar-mastery progress directly inside your DAW project file (`NVRC` v1 chunk) and auto-hydrates `/dev/shm/nova-riff-sync` immediately when a project opens.
  - **Off-RT `AF_UNIX` JSON Control Socket**: Exposes `/tmp/novariff-clap-<pid>-<inst>.sock` for live chart updates, host dirty-state marking (`clap_host_state.mark_dirty`), and track metadata sync.
- **Sub-12 ms 3-Lane Dry DI C++20 DSP Engine**
  - **Lane 0 (2–3 ms Onset)**: 800 Hz HPF + fast/slow rectified envelope ratio + 256-point half-wave spectral flux with loopback latency offset compensation.
  - **Lane 1 (3–12 ms Monophonic Pitch & Bass Harmonic Comb)**: Cycfi Q Bitstream Autocorrelation (`BACF`) across Guitar (`70–1400 Hz`) and Bass (`34–550 Hz`) tracking bends, vibrato, slides, and hammer-ons, paired with a 512-sample 2nd/3rd/4th harmonic-comb pre-lock for fast 4-string Bass `E1` (`41.2 Hz`) and `Drop-D1` (`36.7 Hz`) lock.
  - **Lane 2 (8–12 ms Chart-Guided Polyphonic Chord Verifier)**: Sliding 512-sample Blackman-Harris sparse Goertzel/CQT harmonic filterbank + 2048-sample sustain refiner scoring expected chord voicings against neighbor mistakes (major/minor 3rd swaps, `±1` fret shifts, wrong bass root).
- **Multi-Pass Loop Auto-Comper & Riff Repeater**
  - Pre-allocated RAM loop capture (`up to 16 passes × 32 bars` at 48 kHz) stitching the highest-scoring pass per bar via `±12 ms` phase-correlated zero-crossing search + `15 ms` equal-power (`sin`/`cos`) crossfades, 85 Hz Butterworth rumble HPF, and `-1.5 dBFS` ceiling into an exact bar-length 24-bit PCM WAV.
  - **Signalsmith Stretch** `0.25x..1.25x` pitch-preserved Riff Repeater backing stem playback and **Wait-For-Note** practice freeze mode.
- **120+ fps Native 3D Note Highway (`nova-riff-app`), Practice Mode & Guitar Pro Importer**
  - Resizable SDL3 + OpenGL 3.3 Core perspective 6-string / 4-string highway with **aspect-preserving crisp UI scaling**, a zero-jump 15-fret hysteresis camera, glowing active strings with front-neck landing targets & finger dots, gold hand-position fret posts, pearloid inlays, teal strummed chord panes vs dashed fingerpick frames, curved hammer-on/pull-off legato arcs, palm-mute X marks, slide arrows, bend chevrons, a smoothed studio tuner, clickable bidirectional Practice Mode (`50%` / `75%` / `85%` / `100%` synced with DAW BPM), Bar Mastery Strip, PipeWire standalone fallback, and `--render-preview` PNG mode for headless CI verification.
  - Built-in `.gp3` / `.gp4` / `.gp5` binary and `.gp` / `.gpx` (`libzip` + `pugixml` GPIF XML) importer compiling directly to `nova.riff.chart.v1`.
- **Optional Blood `v0.0.24` Brain (`nova_riff_brain`) with Pure C++20 Fallback**
  - Supports linking the optional zero-heap-allocation Blood `v0.0.24` static/shared library for Viterbi DP fretboard tabbing, 5-level Dynamic Difficulty scaling, pass scoring, and contract-verified comp selection — while building cleanly out of the box with a pure C++20 fallback when Blood is not installed.

---

## Repository Layout

```text
.
├── CMakeLists.txt
├── LICENSE
├── blood/
│   └── nova_riff_brain/         # Optional zero-alloc Blood v0.0.24 Viterbi tabbing & comp brain
├── cmake/
│   └── clap_plugin.cmake        # Standalone NOVARiff.clap & test_clap_plugin CMake module
├── docs/
│   └── nova-riff-preview.png    # 1440x900 3D guitar highway showcase render
├── include/
│   ├── nova_riff_clap.h         # CLAP constants & Frozen Contract 1 (/dev/shm/nova-riff-sync)
│   ├── nova_riff_shm.h          # Lock-free SHM reader/seqlock snapshot helpers
│   ├── nova_riff_dsp.h          # 3-lane onset / BACF pitch / CQT chord verifier
│   ├── nova_riff_comper.h       # Multi-pass RAM loop DI comper
│   ├── nova_riff_stretcher.h    # Signalsmith Stretch Riff Repeater wrapper
│   ├── nova_riff_chart.h        # nova.riff.chart.v1 data model
│   ├── nova_riff_gp.h           # Guitar Pro (.gp3/.gp4/.gp5/.gpx/.gp) importer
│   └── nova_riff_highway.h      # 3D OpenGL + software highway renderer
├── src/
│   ├── plugin/clap_entry.cpp    # Dependency-free NOVARiff.clap implementation
│   ├── dsp/                     # Onset, BACF pitch, chord verifier, loop comper, stretcher
│   ├── gp_import/               # Guitar Pro binary & GPIF XML parser
│   ├── ui/                      # Highway renderer, theme loader, DAW RPC, PipeWire capture
│   └── main.cpp                 # nova-riff-app entry point
├── tests/
│   ├── test_clap_plugin.cpp     # CLAP pass-through, SHM seqlock, IPC & NVRC state round-trip
│   ├── test_riff_dsp.cpp        # Sub-12ms latency, chord rejection & 3-pass comp splice tests
│   └── test_gp_and_ui.cpp       # Guitar Pro importer & offscreen highway render tests
└── third_party/
    ├── clap/                    # Official MIT CLAP headers (free-audio/clap)
    ├── cycfi_q/                 # MIT Cycfi Q pitch detection headers
    └── signalsmith-stretch/     # MIT Signalsmith Stretch & Linear headers
```

---

## Building from Source

### System Prerequisites (Linux)

- C++20 compiler (`GCC >= 12` or `Clang >= 16`), `CMake >= 3.20`, and `Ninja` or `Make`
- For `nova-riff-app`: `SDL3`, `OpenGL`/`EGL`, `libpipewire-0.3`, `libzip`, `pugixml`
- Note: `NOVARiff.clap` has **zero** external runtime dependencies beyond standard Linux `libpthread`, `librt`, and `libdl` (CLAP headers are vendored in `third_party/clap/`).

On Arch Linux:

```bash
sudo pacman -S --needed base-devel cmake ninja pkgconf sdl3 mesa libpipewire libzip pugixml
```

### Build & Run Tests

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

### Install `NOVARiff.clap`

Copy the built plugin into your user CLAP directory so Bitwig Studio, Reaper, or Ardour discovers **NOVA Riff** (`io.github.calebhat.nova-riff`):

```bash
mkdir -p ~/.clap
cp -f build/NOVARiff.clap ~/.clap/NOVARiff.clap
```

### Standalone `NOVARiff.clap` Build (Zero System Libraries Required)

If you only want to build and verify `NOVARiff.clap` on a minimal machine without SDL3 or PipeWire:

```bash
mkdir -p build-clap
g++ -std=c++20 -O3 -fPIC -fvisibility=hidden -shared \
  -Iinclude -Ithird_party/clap/include \
  src/plugin/clap_entry.cpp \
  -o build-clap/NOVARiff.clap -pthread -lrt -ldl
```

---

## Highway Keyboard Shortcuts

| Key | Action |
| :--- | :--- |
| `Space` | Toggle DAW play / pause |
| `R` | Toggle Riff Repeater practice loop |
| `[` / `]` | Decrease / increase Riff Repeater speed (`-5%` / `+5%`) |
| `-` / `=` | Shift active loop `-4` / `+4` bars |
| `W` | Toggle Wait-For-Note practice mode |
| `1`..`5` | Live Rocksmith Dynamic Difficulty level (`1` = roots .. `5` = full voicings) |
| `C` | Export & drop winning multi-pass auto-comp WAV onto the DAW timeline |
| `M` | Mute previous take and start fresh re-comp |
| `I` | Invert string lane order (standard vs tab orientation) |
| `T` | Toggle full precision cents strobe/needle tuner |
| `?` | Toggle keyboard shortcut overlay |
| `Q` | Quit `nova-riff-app` |

---

## Shared Memory & CLAP IPC Contract

- **POSIX Shared Memory (`/dev/shm/nova-riff-sync`, `1,311,104` bytes, `kNovaRiffMagic = 0x4E565246` `"NVRF"`, `version = 2`)**
  - Cache Line 0 (`64 B`): `magic`, `version`, `seq` seqlock, `ppq_position`, `bpm`, `ppq_loop_start`, `ppq_loop_end`, `host_sample_pos`, `updated_monotonic_ns`.
  - Cache Line 1 (`64 B`): `flags` (`IsPlaying`, `IsLooping`, `IsRecording`, `TapActive`, `HasChart`), `sample_rate`, `block_size`, `writer_pid`, `write_count`, `input_peak_bits`.
  - Cache Lines 2..5 (`256 B`): `chart_seq` seqlock, `chart_len`, `ipc_sock_path[112]`, `track_name[128]`.
  - Audio Ring (`1,048,576 B`): `float di_ring[262144]` dry channel-0 DI ringbuffer.
  - Embedded Chart (`262,144 B`): `char chart_json[262144]` UTF-8 `nova.riff.chart.v1` JSON hydrated from DAW project state.
- **Off-RT `AF_UNIX` Newline-Delimited JSON Commands (`/tmp/novariff-clap-<pid>-<inst>.sock`)**
  - `{"cmd": "ping"}`
  - `{"cmd": "get_info"}`
  - `{"cmd": "set_riff_chart", "chart": <object_or_json_string>}` (publishes to SHM & invokes `clap_host_state.mark_dirty` on main thread)
  - `{"cmd": "get_riff_chart"}`
  - `{"cmd": "set_track_meta", "track_name": "Live Guitar"}`

---

## License & Third-Party Attribution

**NOVA Riff** is released under the **MIT License** (`Copyright (c) 2026 calebhat`). See [`LICENSE`](LICENSE) for full terms.

NOVA Riff gratefully builds on the following MIT-licensed open-source projects:

- **[CLAP (Clever Audio Plug-in API)](https://github.com/free-audio/clap)** — MIT License, Copyright (c) 2021 Alexandre Bique (`third_party/clap/LICENSE`).
- **[Cycfi Q DSP Library](https://github.com/cycfi/q)** — MIT License, Copyright (c) 2014–2026 Joel de Guzman (`third_party/cycfi_q/LICENSE`).
- **[Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) & [Signalsmith Linear](https://github.com/Signalsmith-Audio/linear)** — MIT License, Copyright (c) 2022 Geraint Luff / Signalsmith Audio Ltd. (`third_party/signalsmith-stretch/LICENSE`).
- **Optional Blood `v0.0.24` (`nova_riff_brain`)** — MIT License, zero-heap-allocation Viterbi fretboard solver, dynamic difficulty scaler, and multi-pass comp selector (optional compile-time acceleration with automatic pure C++20 fallback).

---

## Part of the NOVA Open-Source Suite

This repository is part of the modular [**NOVA Open-Source Suite**](https://github.com/calebhat/nova-suite) — [browse all `nova-suite` repositories on GitHub](https://github.com/calebhat?tab=repositories&q=topic:nova-suite).
