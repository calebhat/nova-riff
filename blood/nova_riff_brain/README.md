# `nova_riff_brain` — Zero-Heap-Alloc Blood v0.0.24 Music, Tabbing, Grading & Comping Brain

Implements NOVA Riff's deterministic music theory, Viterbi DP fretboard tabbing, 5-level Rocksmith Dynamic Difficulty scaling, real-time `<50ns` hit/pocket classification, Riff Repeater speed progression, and contract-verified multi-pass loop comping in idiomatic **Blood v0.0.24**.

## Artifacts

- **`bin/libnova_riff_brain.so`** (`277,224` bytes, `--release --emit cdylib --opt 3 --lto thin`) — C-ABI shared library loaded via `ctypes.CDLL` in `daemon/blood_riff.py` or `dlopen` in C++20.
- **`tools/blood/nova_riff_brain/libnova_riff_brain.a`** (`1,108,238` bytes, `--release --emit staticlib --opt 3`) — static library linked directly into `nova-riff-app`.
- **`tools/blood/nova_riff_brain/nova_riff_brain.h`** (`2,075` bytes, `--emit-header`) — generated C/C++ header exporting Frozen Contract 4.
- **`bin/nova-blood-riff`** (`303,784` bytes stripped, `--release --opt 3`) — standalone CLI (`compile-chart`, `score-pass`, `select-comp`, `bench`, `--help`).
- **`daemon/blood_riff.py`** — thread-safe Python client (`ctypes` -> CLI -> pure-Python fallback under `NOVA_DISABLE_BLOOD=1`, zero eager `numpy`/`scipy` imports).

## Frozen Contract 4 C-ABI (`nova_riff_brain.h`)

```c
uint64_t nova_riff_compile_chart(const uint8_t *req_ptr, size_t req_len, uint8_t *out_ptr, size_t out_len);
uint64_t nova_riff_score_pass(const uint8_t *req_ptr, size_t req_len, uint8_t *out_ptr, size_t out_len);
uint64_t nova_riff_select_comp(const uint8_t *req_ptr, size_t req_len, uint8_t *out_ptr, size_t out_len);
int32_t  nova_riff_grade_hit_raw(int32_t expected_midi, int32_t detected_midi, int32_t cents_err, int32_t onset_err_ms, int32_t is_chord, int32_t chord_score_x1000);
```

- Buffer-writing exports return UTF-8 JSON byte length written, or `0` on error/overflow.
- Foreign threads call `blood_thread_enter()` once before invoking JSON exports and `blood_thread_leave()` on thread teardown.

## Modules

- `package.blood` — Manifest (`caps: [.Stdio, .Env, .Clock]`, `ffi: Ffi { symbols: ["nova_riff_*"] }`).
- `types.blood` — Compact `<= 64B` `@derive(Copy)` event structs, typed effects (`RiffSink`, `RiffReader`, `RiffClock`), zero-alloc JSON scanner & deterministic serializers.
- `viterbi_tab.blood` — `@budget(max_heap_allocs: 0)` Viterbi DP fretboard solver for 6-string Guitar (`EADGBE`, Drop-D `DADGBE`, custom) and 4-string Bass (`EADG`, Drop-D `DADG`, custom), ergonomic chord grip & finger assigner, technique inferrer (`hammer_on`, `pull_off`, `slide`, `palm_mute`, `bend`, `vibrato`, `harmonic`), and 4-fret `hand_boxes` grouper emitting `nova.riff.chart.v1`.
- `difficulty.blood` — `@budget(max_heap_allocs: 0)` 5-level Rocksmith Dynamic Difficulty scaler (`1=downbeat roots`, `2=quarter roots/5ths`, `3=core groove/dyads`, `4=triads/most notes`, `5=full voicings/riffs`).
- `grader_comp.blood` — `@budget(max_heap_allocs: 0)` `grade_hit_scalar`, bar-by-bar pass mastery grader + Riff Repeater speed progression (`+5%` after 2 qualifying passes with `accuracy>=95%` & `pocket>=85%`, `-5%` below `65%`, clamped `25..100`), and `requires`/`ensures`-verified multi-pass comp winner selector (`0.45*pitch_chord + 0.35*pocket + 0.12*snr + 0.08*boundary_continuity`, unclipped preference).
- `exports.blood` — Frozen Contract 4 `@export` C-ABI entry points.
- `main.blood` — CLI entry point for `bin/nova-blood-riff`.
- `tests.blood` — 16 unit tests including `@budget(max_heap_allocs: 0)` proof, contract checks, overflow sentinel verification, and typed effect substitution.

## Verification & Benchmark Summary (`BENCHMARK.json`)

- `blood check`: `ok: check`
- `blood test`: **`16/16 passed`** (`0` failed, `0` skipped, `0` refused)
- `blood lint`: **`ok: 0 lint findings`**
- Parity suite (`run_bench.py`): **`11/11 checks passed`** across C++20 staticlib, Python `ctypes`, CLI subprocess, multi-threaded `ctypes`, and `NOVA_DISABLE_BLOOD=1` pure-Python fallback.

| Operation | C++20 Static (`libnova_riff_brain.a`) | Python `ctypes` (`libnova_riff_brain.so`) | Blood CLI (`nova-blood-riff`) | Pure Python Fallback | Speedup |
|---|---:|---:|---:|---:|---:|
| `nova_riff_grade_hit_raw` | **12.60 ns** | 0.75 µs | — | 1.56 µs | **123.81x** (C++ vs Python) |
| `nova_riff_compile_chart` | **4.01 µs** | 23.57 µs | 581.26 µs | 72.43 µs | **18.05x** (C++ vs Python) / **24.66x** (`ctypes` vs CLI) |
| `nova_riff_score_pass` | — | 19.45 µs | 582.25 µs | 13.28 µs | **29.94x** (`ctypes` vs CLI) |
| `nova_riff_select_comp` | — | 23.05 µs | 644.43 µs | 13.56 µs | **27.96x** (`ctypes` vs CLI) |
| Composite 5,000-iter kernel | **8.21 ms** (`1.64 µs/iter`) | — | — | 1,045.05 ms (`209.01 µs/iter`) | **127.34x** |

## Build Commands

```bash
BLOOD_BIN="${BLOOD_HOME:+$BLOOD_HOME/bin/}blood"
cd tools/blood/nova_riff_brain
"$BLOOD_BIN" check && "$BLOOD_BIN" test && "$BLOOD_BIN" lint
"$BLOOD_BIN" build --release --emit cdylib --opt 3 --lto thin -o ../../../bin/libnova_riff_brain.so
"$BLOOD_BIN" build --release --emit staticlib --emit-header nova_riff_brain.h --opt 3 -o libnova_riff_brain.a
"$BLOOD_BIN" build --release --opt 3 -o ../../../bin/nova-blood-riff
strip --strip-all ../../../bin/nova-blood-riff
NOVA_BENCHMARK_RUN=1 python3 run_bench.py
```
