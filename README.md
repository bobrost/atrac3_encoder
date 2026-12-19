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
| `--allocation nmr\|sum` | Bit allocation rule: give every audible block a floor precision, then refine the block with the worst noise-to-mask ratio (NMR: how far the coding noise rises above the masking threshold) (default); or minimize the summed perceptual error |
| `--floor-bits <n>` | With the `nmr` allocation: the floor precision in bits per value (default 2, which is table 1; 0 for none) |
| `--post-masking-decay <dB/ms>` | How fast masking falls after a sound ends (default 0.3; 0 turns post-masking off) |
| `--level-error-weight <w>` | How strongly bit allocation keeps each block's decoded level near the source's, which reduces flutter (default 1; 0 turns it off) |
| `--table-change-penalty <c>` | Cost of changing a block's quantization table from the previous frame (default 0, off) |
| `--preserve-energy-from <b>` | Round each block's values so its quantized energy matches the original's, from block `b` (0-31) up (default 0, every block; -1 for plain rounding) |
| `--no-scale-factor-search` | Use the smallest scale factor that holds each block's peak, instead of also trying larger ones while they measure better |
| `--level-dependent-spreading` | Masking model: louder sounds mask further up in frequency, using Terhardt's level-dependent slope (default off: it didn't improve the benchmark) |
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
signal to the absolute threshold of hearing, `peaq` computes the mask the way PEAQ's ear model
does (independent of the encoder's model, so it's the one to compare encoders with), and `ath`
uses the absolute threshold only, which counts masked error as audible. Choose with `--model` for
`compare`, or `--measure-model` for `encoder --measure`. Scores from different models aren't
comparable.

Besides the RMS error, `compare` reports three measures modeled on PEAQ's: the total
noise-to-mask ratio (coding noise over the threshold in quarter-Bark bands, so each critical band
counts equally), the share of distorted frames (some band more than 1.5 dB over its threshold),
and the audible bandwidth of the source and the decoded audio.

The masking model works in half-Bark critical bands. Masking spreads between bands; a band's own
energy caps its threshold at low frequencies, so loud bass can't hide quieter bass; and after a
sound, its masking falls linearly in dB over time (post-masking).

Both tools also report flutter: how much the decoded level, relative to the source's, jumps
between successive 11.6 ms moments. The frame-by-frame error can't see this, but a level that
wobbles from moment to moment is audible even when each moment's error is masked.

`compare` also takes `--auto-align`, which finds and undoes a decoder's delay (for example,
1093 samples for Sony's LP2 files), and `--summary-json`, which writes the scores in a compact form
for scripts.

### Benchmarking

`tools/benchmark.mjs` encodes the test mix with this encoder's variants, measures them and the
reference codecs (LAME CBR and VBR, Sony's remote LP2 encoder, and atracdenc) against the lossless
source with the `peaq` model, and prints a ranked report with the error, noise-to-mask, distorted
frames, bandwidth, worst cases, flutter, and a breakdown by clip:

```
tools/benchmark.mjs --label "what changed"
```

It writes the report, the decoded files (for listening), and a history of every run (for the
change since the last run) to `data_local/benchmark/`. It expects the test mix and reference
encodings in `unused/data/` (see `--help` to point elsewhere).

For a full rating, run `tools/peaq.mjs` afterwards: it rates every clip of every decoded file
with PEAQ itself (ITU-R BS.1387, using `peaqb`, with `ffmpeg` to resample to 48 kHz), and checks
how well each of the benchmark's measures agrees with PEAQ, clip by clip and in ranking the
encoders. It writes `data_local/benchmark/peaq.md`. See `docs/quality_plan.md` for the current
results and plans.

## Repository layout

| Path | Contents |
|---|---|
| `src/` | Encoder, decoder, comparison, and unit test sources |
| `data/` | Small committed test fixtures used by the unit tests |
| `data_local/` | Local-only test audio and notes (git-ignored); the encoder and decoder read their default input from here when `-i` isn't given |
| `evaluation/` | Track list and a page that generates an ffmpeg command to build a test clip compilation |
| `tools/` | `wav_compare_viewer.html`, a viewer for `--measure-json` and `compare -o` output |
