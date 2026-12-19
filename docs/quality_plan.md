# Encoding quality plan

How to measure this encoder's quality honestly, what we've learned so far, and the approaches to
try next, in order.

## Goal

First, match or beat atracdenc using the same feature set it uses: spectral blocks only, with no
gain control and no tonal components. (atracdenc's tonal components don't work well and are
generally disabled.) Only then add encoding features (gain control, tonal components), and aim for
Sony's remote encoder and LAME.

## Measuring quality

### What went wrong

The benchmark's primary score (`compare --model masking`) uses the same psychoacoustic model that
the encoder allocates bits against. The encoder pushes its noise right up to that model's
threshold, and the metric then reports almost no audible error, so the two agree with each other
whatever the model's accuracy. By that metric this encoder ranked first, ahead of LAME and Sony.
An independent measure disagrees.

### PEAQ results (tools/peaq.mjs)

PEAQ (ITU-R BS.1387, basic version, via peaqb) rated each 15-second clip of the test mix at 48 kHz.
ODG is the Objective Difference Grade: 0 imperceptible, -1 perceptible but not annoying,
-2 slightly annoying, -3 annoying, -4 very annoying.

| Encoder                                    | Mean ODG | Worst clip ODG | Rank by our own metric |
|--------------------------------------------|---------:|---------------:|-----------------------:|
| LAME CBR 128 kbps                          |    -0.72 |          -1.64 |                      2 |
| LAME VBR q5                                |    -0.83 |          -1.70 |                      3 |
| Sony LP2, remote encoder                   |    -1.05 |          -1.39 |                      4 |
| atracdenc LP2                              |    -1.42 |          -2.05 |                      5 |
| This encoder: masking (default)            |    -1.91 |          -2.47 |                      1 |
| This encoder: absolute threshold only      |    -2.44 |          -2.95 |                      6 |
| This encoder: constant table 4             |    -2.53 |          -3.08 |                      7 |

- PEAQ ranks the reference codecs in the expected order (LAME, Sony, atracdenc), which supports
  trusting it over our metric.
- atracdenc beats this encoder on 17 of 18 clips.
- Checks: the source against itself scores +0.22; our file misaligned by about 6 ms drops from
  -2.43 to -3.08, so the alignment (decoder delay and polarity, from the benchmark) is right.

PEAQ's model output variables on one clip (Metallica) show where we lose:

| Measure                                                       | Ours  | Sony  | LAME CBR |
|---------------------------------------------------------------|-------|-------|----------|
| Frames with noise clearly over PEAQ's masking threshold        | 47%   | 18%   | 0.2%     |
| Modulation (envelope) difference                              | 22.1  | 16.9  | 13.1     |
| Noise loudness                                                | 0.55  | 0.33  | 0.22     |
| Bandwidth detected in the decoded file                        | ~15.1 kHz | ~16.3 kHz | ~17.0 kHz |

The first row is the main finding: noise placed exactly at our threshold is audible to PEAQ in
nearly half the frames. The modulation difference fits the flutter we heard (blocks switching on
and off), and the bandwidth is the lowest of the codecs.

### Our own measures, made PEAQ-like

The benchmark's measures were changed to follow PEAQ's approach, without fitting any numbers to
PEAQ's ratings:

- **An independent threshold** (`compare --model peaq`, `PeaqMaskingModel`): PEAQ's FFT ear model
  mask, with outer and middle ear weighting, internal ear noise, level-dependent spreading added
  with an exponent of 0.4, time spreading, and a mask 3 dB below the excitation (rising to about
  7 dB at the top). No tonality offset. The encoder never uses it, so it can't agree with itself.
- **Critical bands, not FFT bins**: noise-to-mask is measured in quarter-Bark bands and averaged
  over bands, so each critical band counts equally. Averaging over 21.5 Hz bins let everything
  above 5 kHz (77% of the bins) dominate.
- **Total noise-to-mask** (PEAQ's TotalNMR), **distorted frames** (some band more than 1.5 dB over
  its mask, PEAQ's RelDistFrames) and **bandwidth** (PEAQ's BandwidthRef and BandwidthTest, but
  measured against the threshold of hearing instead of a noise floor above 21.6 kHz).

Agreement with PEAQ's ODG over the 8 encoders and 18 clips (correlation, 1 = perfect; `tools/peaq.mjs`
recomputes this every run):

| Threshold | Measure             | Per clip (Spearman) | Encoder ranking |
|-----------|---------------------|--------------------:|----------------:|
| `peaq`    | Error (RMS dB)      |                0.88 |            1.00 |
| `peaq`    | Total noise-to-mask |                0.91 |            0.95 |
| `peaq`    | Distorted frames    |                0.83 |            0.98 |
| both      | Lost bandwidth      |                0.72 |            0.88 |
| `masking` | Error (RMS dB), the old primary score | 0.37 |         0.43 |
| `masking` | Distorted frames    |                0.35 |            0.31 |

With the encoder's own threshold, nearly every frame of every encoder counted as distorted (85 to
98%), so that measure couldn't separate them; with PEAQ's threshold it runs from 20% (LAME CBR) to
93% (constant bits). The benchmark now ranks by the `peaq` error and orders the encoders as PEAQ
does, except that Sony and LAME VBR swap places (0.65 vs 0.66 dB, a near-tie).

Caveats:
- Some of the agreement is by construction: these measures copy parts of PEAQ, so they agree with
  PEAQ, not necessarily with listeners. It's still useful, since the benchmark takes 20 seconds and
  PEAQ takes 4.5 minutes.
- The bandwidth is measured against the threshold of hearing (5 to 10 dB above it), so it reads
  about 12 kHz for the source: little above that is audible at typical levels on these clips.
  The difference between source and decoded bandwidth is what matters.

### How to measure from now on

- **PEAQ mean ODG is the primary score**, with the worst clip as a second check. Run
  `tools/benchmark.mjs`, then `tools/peaq.mjs`.
- **The benchmark's `peaq` measures are a fast stand-in** for quick experiments. Confirm a result
  with PEAQ before keeping it.
- **The encoder's own `masking` model is for diagnosis only.** It's useful for seeing where in time
  and frequency the encoder exceeds its own threshold, not for judging quality.
- **Listen before accepting a change**, especially one that moves PEAQ by less than about 0.1. LAME
  was tuned mainly by listening tests (ABX / hidden reference), not objective metrics.
- **Don't overfit PEAQ either.** It dates from the late 1990s and was designed for small
  impairments. Consider adding a second, independent metric: ViSQOL v3 correlates better than PEAQ
  Advanced with listening tests on codecs (0.81 vs 0.65 in one study), and the 2f-model did best in
  another. Keep a few clips out of tuning, and check that they improve too.
- Possible tooling: run PEAQ from the benchmark script with an option, and record PEAQ results in
  the benchmark history.
- Possible next steps for our measures: PEAQ's modulation difference (in place of, or beside,
  flutter) and noise loudness, which are among the MOVs where we trail most.

## Approaches to try

Each is an experiment: implement it behind an option, run the benchmark and PEAQ, listen, and keep
it only if PEAQ (and listening) improve. Earlier changes were tuned with our own metric and the
flutter measure, so they need re-checking with PEAQ too (see the end of this list).

### 1. A constant floor, then AAC-style allocation of the remaining bits (implemented)

Idea: give every audible spectral block a fixed baseline precision first, then spend the bits left
over the way AAC and MP3 encoders do, by repeatedly refining the block whose noise is furthest
above its threshold.

How AAC and LAME allocate: two nested loops. The inner loop quantizes and counts bits to meet the
rate. The outer loop finds bands whose noise exceeds the allowed distortion (noise-to-mask ratio
above 0 dB), amplifies them (finer quantization), and repeats until no band is over or the bits run
out, keeping the best attempt. In ATRAC3, a block's table selector sets its quantization precision,
so "amplify a band" becomes "move a block to a finer table".

How this differs from the original allocator (`--allocation sum`): that one minimizes the sum of
squared dB above the threshold. Noise below the threshold costs nothing, so it pushes noise up to
the threshold everywhere; and when bits are short, it may zero a whole block that's only slightly
audible.

Implemented as `--allocation nmr` with `--floor-bits N` (default 2):
- **Audible blocks** are those with any frequency above the absolute threshold of hearing (not the
  masking threshold, so a masking model error can't switch a block off). Silent blocks stay empty.
- **The floor** is given in bits per value, as in the original end-to-end encoder (which used 4,
  table 4). It selects the finest table whose constant-length code uses at most that many bits per
  value: 2 is table 1 (values -1, 0, +1), 3 is table 3, 4 is table 5. Variable-length coding of
  the same table usually costs less. Audible blocks get it lowest frequency first, while the budget
  allows.
- **The remaining bits** go, one table step at a time, to the audible block with the highest
  noise-to-mask ratio: the mean over its frequencies of noise power over threshold power.
- Both coding modes are tried; the one with the lower worst noise-to-mask ratio is kept.

Lesson from the first attempt: comparing block totals (block energy against block threshold) went
badly wrong in block 0 (0-172 Hz). The threshold of hearing near 20 Hz is so high that it dominated
the block's total, so the bass block looked inaudible and was coded in only 13% of frames (PEAQ
-2.54). Comparing frequency by frequency fixed it.

Results (PEAQ mean ODG, test mix):

| Variant                                   | Mean ODG | Worst clip | Flutter (bass) |
|-------------------------------------------|---------:|-----------:|---------------:|
| `--allocation nmr`, 2-bit floor           |    -1.83 |      -2.57 |    1.28 (0.25) |
| `--allocation sum` (current default)      |    -1.91 |      -2.47 |    1.23 (0.27) |
| `--allocation nmr`, no floor              |    -1.95 |      -2.55 |    1.24 (0.23) |
| `--allocation nmr`, 3-bit floor           |    -2.02 |      -2.59 |    1.52 (0.31) |
| `--allocation nmr`, 4-bit floor           |    -3.16 |      -3.46 |              - |
| atracdenc, for reference                  |    -1.42 |      -2.05 |    1.31 (0.29) |

- The 2-bit floor is the best so far, but only by 0.08, which is within listening-test territory;
  the worst clip got slightly worse. Listen before making it the default.
- Floors of 3 and 4 bits cost too much of the budget (about 1500 bits per channel per frame).
- It closes only a small part of the gap to atracdenc (0.41), so the allocation rule isn't the main
  problem. The thresholds themselves are the next suspect (approach 5).
- Both allocators leave blocks 29-31 (above about 15.2 kHz) empty in nearly every frame, and block
  28 (13.8-15.2 kHz) mostly empty, while atracdenc and Sony reach about 16.3 kHz (approach 4).

Still to try within this approach:
- The upgrade order: best noise-to-mask reduction per bit, instead of worst block first.
- A floor that stops at a chosen bandwidth.

### 1b. Energy-preserving rounding (implemented, `--preserve-energy-from`)

From atracdenc: after rounding a block's values, values within 0.25 of halfway between two
mantissas are rounded the other way, closest to halfway first, whenever that brings the block's
quantized energy closer to the original's. Coarse tables round many small values to zero, so
plain rounding loses energy. atracdenc does this from block 19 (about 4.8 kHz) up, and instead
gives the lowest 10 blocks an extra table step when their energy is off by more than -30%/+20%.

PEAQ, 18 clips (atracdenc: -1.42):

| Variant                     | Mean ODG | Worst clip | Clips improved |
|-----------------------------|---------:|-----------:|---------------:|
| sum (default), plain        |    -1.91 |      -2.47 |                |
| sum, from block 19          |    -1.85 |      -2.39 |       17 of 18 |
| sum, from block 0           |    -1.79 |      -2.32 |       18 of 18 |
| nmr (2-bit floor), plain    |    -1.83 |      -2.57 |                |
| nmr, from block 19          |    -1.76 |      -2.43 |       18 of 18 |
| nmr, from block 0           |    -1.69 |      -2.63 |       16 of 18 |

- It's the largest single gain so far (0.12 to 0.13 from every block), costs no bits, and helps
  nearly every clip; the biggest gains are on Alanis Morissette, Pixies, Tool and Metallica.
- nmr from block 0 has the best mean but slips on the two quietest, most tonal clips (Chant -0.15,
  Weber -0.09), which the sum rule doesn't.
- **The benchmark's PEAQ-style measures barely moved** (error 1.26 to 1.26, distorted frames 60.8%
  to 60.5%). They compare magnitude spectra frame by frame, so they don't see what this fixes: lost
  energy and level wobble, which PEAQ hears through its noise loudness and modulation measures.
  Confirm changes like this with PEAQ itself.
- **Now the default for every block** (`--preserve-energy-from -1` restores plain rounding). The
  full benchmark rerun reproduced the numbers above: sum -1.79, nmr -1.69, atracdenc -1.42.
- **nmr is now the default allocation** (`--allocation sum` for the other rule).

With energy preservation on, two follow-up checks:

| Variant                                        | Mean ODG | Worst clip |
|------------------------------------------------|---------:|-----------:|
| nmr, 2-bit floor (table 1)                     |    -1.69 |      -2.63 |
| nmr, no floor                                  |    -1.84 |      -2.60 |
| nmr, 3-bit floor (table 3)                     |    -1.97 |      -2.63 |
| sum, allocating against the `peaq` mask model  |    -1.95 |      -3.16 |
| nmr, allocating against the `peaq` mask model  |    -2.25 |      -2.98 |

- The 2-bit floor stays. A "1-bit" floor isn't available: the coarsest table (-1, 0, +1) costs 2
  bits per value with constant-length codes (about 1 to 1.5 with variable-length codes), so a 1-bit
  setting selects no floor at all.
- Allocating against the same mask the benchmark measures with improved the benchmark's error
  (sum 1.26 to 0.49 dB) but made PEAQ worse, with much more bass flutter (1.38 dB below 500 Hz).
  This shows the overfitting risk directly: keep the encoder's model and the measuring model separate.

### 1c. Scale factor search (implemented, on by default; `--no-scale-factor-search` turns it off)

Each block used to take the smallest scale factor that holds its peak. Now, for each block and
table, the allocation also measures the next scale factors up (each step is 2 dB), and keeps
stepping while the block improves by the allocation rule's own measure (noise-to-mask for `nmr`,
summed error for `sum`), or keeps the same quality in fewer bits. The allocator then chooses tables
from those improved options.

PEAQ, 18 clips, energy preservation on (atracdenc: -1.42):

| Variant                                      | Mean ODG | Worst clip | Clips improved |
|----------------------------------------------|---------:|-----------:|---------------:|
| nmr, no search                               |    -1.69 |      -2.63 |                |
| nmr, search both ways until no improvement   |    -2.11 |      -2.81 |        3 of 18 |
| nmr, search up, and at most one step down    |    -1.84 |      -2.56 |        3 of 18 |
| **nmr, search up only (default)**            |**-1.66** |  **-2.49** |   **16 of 18** |
| sum, no search                               |    -1.79 |      -2.32 |                |
| sum, search both ways                        |    -1.93 |      -2.49 |        0 of 18 |
| sum, search up only                          |    -1.78 |      -2.26 |       13 of 18 |

- **Searching down sounds much worse.** Left free, the search stepped down in about 40% of all
  blocks (60% of table 1 blocks), some by 3 or more steps: a smaller scale factor clips the block's
  loudest values so the quieter ones quantize more finely. The mean noise-to-mask over a block's
  frequencies rewards that, but it flattens the strongest peaks, which PEAQ hears clearly. So our
  per-block measures shouldn't be allowed to trade peak accuracy for average accuracy.
- Searching up is a small, consistent gain, and also improves the worst clip. Encoding takes about
  as long as before (well under real time).

### 1d. Idea: search scale factor, table and bits jointly in the allocation loop

Extend 1c: instead of fixing each block's scale factor per table before allocating, encode each
block with a range of scale factors and tables, and give the allocator every resulting option, each
with its bit cost and quality. The allocation loop then chooses among all of them, so a step can
mean "same table, larger scale factor, fewer bits" as well as "finer table". For each block, prune
the options to the convex hull of quality against bits (drop any option that another beats on both),
so the loop stays fast. Lessons from 1c apply: measure quality in a way that doesn't reward
clipping peaks (for example, add a cost for clipped values, or rate the peak frequencies
separately), and confirm with PEAQ rather than the proxy.

### 2. A safety margin below the threshold

Only matters for `--allocation sum`: the worst-first rule spends every bit anyway, and lowering all
thresholds by the same margin doesn't change which block is worst. For that rule, what matters is
the thresholds' shape across frequency, not their level.

Aim for noise some dB below our threshold rather than at it, since our model's threshold is evidently
higher than PEAQ's in many frames. Try a global margin of 3, 6 and 10 dB. If the best margin varies
a lot with frequency or with tonality, that points to which part of the model is miscalibrated
(approach 5).

### 3. Equal noise-to-mask ratio when bits run short

Part of approach 1, but worth testing alone with the current allocator: replace the sum of squared
dB over the threshold with a cost that penalizes the worst block more (for example, a higher power,
or minimax), so excess noise spreads across blocks instead of piling up in a few.

### 4. Consistent bandwidth

LAME low-passes at about 15.5 kHz at 128 kbps and still measures widest here; our constant-table
mode trims blocks off the top until each frame fits, so its bandwidth changes from frame to frame.
Try a fixed top block (for example, block 29, about 16.5 kHz, or block 27, about 13.8 kHz) and spend
the saved bits below it. Possibly choose the bandwidth per track or per section, but avoid changing
it from frame to frame.

### 5. Model accuracy, checked against PEAQ

- Compare our per-band thresholds with PEAQ's masking per frame (from its "frames over threshold"
  measure) to find where ours is too high: which frequencies, tonal or noisy content, loud or quiet.
- Masker offsets (Johnston's 14.5 + Bark dB for tones, 5.5 dB for noise) and the tonality measure.
- A larger analysis FFT (2048 or 4096) for better bass resolution; 4096 improved flutter and our
  metric in an earlier quick test.
- Level-dependent spreading (`--level-dependent-spreading`, Terhardt's slope): off because it didn't
  improve our metric or flutter; re-check with PEAQ.

### 6. Temporal stability

- Table-change penalty (`--table-change-penalty`): off because it didn't reduce flutter; re-check
  with PEAQ, which measures modulation differences directly.
- Level-error weight (`--level-error-weight`): on (1), tuned with our metric and the flutter measure.

### 7. Re-check earlier changes with PEAQ

These were tuned with our own metric or the flutter measure. Run each on and off:
- Post-masking (`--post-masking-decay`, 0.3 dB/ms): it raises thresholds after loud sounds, which
  makes the encoder more permissive, possibly too much.
- The low-frequency minimum signal-to-mask ratio (20 dB, tapering from 3 to 8 Bark).
- The level-error weight.

### Later, beyond atracdenc's feature set

- **Stereo masking:** the model takes both channels so that one channel's signal could help mask the
  other's noise. LP2 codes the channels separately, so be careful: noise that differs between
  channels can be more audible than the same noise in both (binaural unmasking).
- **Gain control,** for pre-echo on sharp attacks (ATRAC3's equivalent of block switching, which
  LAME triggers on surges in perceptual entropy or energy).
- **Tonal components,** coding strong tones separately from the spectral blocks.

## References

- LAME: [GPSYCHO](https://lame.sourceforge.io/gpsycho.php),
  [outer loop](https://lame.sourceforge.io/outer_loop.php),
  [quality and listening tests](https://lame.sourceforge.io/quality.php)
- [Can we still use PEAQ? (arXiv 2212.01467)](https://arxiv.org/pdf/2212.01467)
- [Metric comparison for audio coding and source separation (arXiv 2110.11438)](https://www.arxiv.org/pdf/2110.11438)
- [ViSQOLAudio (Google Research)](https://research.google/pubs/pub43991/)
- [Two-loop bit allocation (NYCU)](https://ir.lib.nycu.edu.tw/bitstream/11536/17434/1/000246925204051.pdf)
- [ATRAC3 (MultimediaWiki)](https://wiki.multimedia.cx/index.php/ATRAC3)
