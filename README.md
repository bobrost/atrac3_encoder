# atrac3_encoder

An in-progress encoder for the MiniDisc ATRAC3 codec.

It currently supports only LP2 (132 kbps stereo). It takes a standard 44.1 kHz, 16-bit stereo PCM
`.wav` file and writes an ATRAC3 LP2 `.wav` file.

The encoder is an early, working version: it produces valid LP2 output, and allocates bits across
the spectrum using a psychoacoustic model (masking thresholds measured every 10 ms). It doesn't yet
use gain control or tonal components, so quality is still a work in progress.

Encoder options worth knowing (see `./encoder --help`):

| Option | Effect |
|---|---|
| `--model ath\|masking` | Thresholds for bit allocation: masking by the signal (default), or the absolute threshold of hearing only |
| `--measure-model ath\|masking` | Thresholds for `--measure` (default `masking`), kept separate so different encodings get scored the same way |
| `--constant-bits` | Skip bit allocation and use one quantization table for every spectral block |
| `--full-scale-db-spl <dB>` | Assumed playback loudness of a full-scale sine wave (default 96 dB SPL) |

## Building

Run `make` (or `make -j 10` for a parallel build). This builds four binaries:

| Binary | Purpose |
|---|---|
| `encoder` | Encode a PCM `.wav` file to ATRAC3 LP2, optionally measuring the result's quality |
| `decoder` | Decode an ATRAC3 LP2 `.wav` file back to PCM |
| `compare` | Measure the perceptual error of a lossy PCM file against its lossless source |
| `test` | Unit tests |

Run any tool with `--help` to list its options.

This has been built and run on macOS with `clang++`, but no other compilers or systems so far.
It uses C++17 for wide compatibility.

## Usage

Encode a file:

```
./encoder -i input.wav -o output_lp2.wav
```

Decode an LP2 file back to PCM:

```
./decoder -i output_lp2.wav -o decoded.wav
```

### Measuring quality

Encode, decode in memory, and report the perceptual error against the source, in one command
(no output file is written unless you also pass `-o`):

```
./encoder -i input.wav --measure
```

This reports the overall perceptual error, plus the median, 95th percentile, and worst analysis
frames. Lower is better, and 0 dB means no error above the threshold of hearing. Add
`--measure-json results.json` to write the full per-frame data, which you can open in
`tools/wav_compare_viewer.html`.

To compare any two PCM files (for example, a file decoded by another ATRAC3 decoder):

```
./compare -l original.wav -e decoded.wav
```

The measurement compares FFT magnitude spectra frame by frame and counts only error above the
perceptual threshold. Both the encoder and `compare` take the threshold from a psychoacoustic
model in `src/psychoacoustics/`: `masking` (the default) adds the masking produced by the source
signal to the absolute threshold of hearing, and `ath` uses the absolute threshold only, which
counts masked error as audible. Choose with `--model` for `compare`, or `--measure-model` for
`encoder --measure`. Scores from different models aren't comparable.

`compare` also takes `--auto-align`, which finds and undoes a decoder's delay (for example,
1093 samples for Sony's LP2 files), and `--summary-json`, which writes the scores in a compact form
for scripts.

### Benchmarking

`tools/benchmark.mjs` encodes the test mix with this encoder's variants, measures them and the
reference codecs (LAME CBR and VBR, Sony's remote LP2 encoder, and atracdenc) against the lossless
source, and prints a ranked report with the weighted average and worst cases, including a
breakdown by clip:

```
tools/benchmark.mjs --label "what changed"
```

It writes the report, the decoded files (for listening), and a history of every run (for the
change since the last run) to `data_local/benchmark/`. It expects the test mix and reference
encodings in `unused/data/` (see `--help` to point elsewhere).

## Repository layout

| Path | Contents |
|---|---|
| `src/` | Encoder, decoder, comparison, and unit test sources |
| `data/` | Small committed test fixtures used by the unit tests |
| `data_local/` | Local-only test audio and notes (git-ignored); the encoder and decoder read their default input from here when `-i` isn't given |
| `evaluation/` | Track list and a page that generates an ffmpeg command to build a test clip compilation |
| `tools/` | `wav_compare_viewer.html`, a viewer for `--measure-json` and `compare -o` output |
