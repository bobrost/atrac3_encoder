// Shared by the benchmark and PEAQ scripts: the encodings they evaluate, the test mix's clips,
// and helpers for running commands.

import { spawn } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

export const REPO_ROOT = path.dirname(path.dirname(fileURLToPath(import.meta.url)));

// Measurement models (compare --model). The first is the primary score, used for ranking:
// "peaq" is PEAQ's ear model mask, independent of this encoder's own model and the best match
// for PEAQ's ratings; "masking" is the encoder's own model, for diagnosis (an encoder can score
// well on it just by agreeing with itself)
export const METRICS = ["peaq", "masking"];
export const PRIMARY_METRIC = METRICS[0];

// Variants of this encoder
export const OUR_ENCODERS = [
  { id: "ours_constant", name: "This encoder: constant bits, no masking", args: ["--constant-bits"] },
  { id: "ours_ath", name: "This encoder: bit allocation, absolute threshold only", args: ["--model", "ath", "--allocation", "sum"] },
  { id: "ours_masking", name: "This encoder: masking, minimize summed error", args: ["--allocation", "sum"] },
  { id: "ours_nmr", name: "This encoder: masking, 2-bit floor, then worst noise-to-mask first (default)", args: [] },
];

// Reference encodings, relative to the data directory. kind "atrac" is an ATRAC3 LP2 file
// decoded with this project's decoder, "pcm" is used as is.
export const REFERENCES = [
  { id: "lame_cbr", name: "LAME 3.100 MP3, CBR 128 kbps", kind: "pcm", file: "codec_rendered/lame_3.100_cbr_128k.wav" },
  { id: "lame_vbr", name: "LAME 3.100 MP3, VBR quality 5", kind: "pcm", file: "codec_rendered/lame_3.100_vbr_qscale_5.wav" },
  { id: "sony_remote", name: "Sony LP2, remote encoder", kind: "atrac", file: "codec/atrac3_lp2_remote_encoder.wav" },
  { id: "atracdenc", name: "atracdenc LP2", kind: "atrac", file: "codec/atrac3disc_atracdenc.wav" },
];

// Run a command, resolving with its combined output (rejects on failure)
// @param logPath If given, the output is also written there
// @param cwd Working directory (default: the repository root)
export function run(command, args, logPath, cwd = REPO_ROOT) {
  return new Promise((resolve, reject) => {
    const child = spawn(command, args, { cwd });
    let output = "";
    child.stdout.on("data", (data) => { output += data; });
    child.stderr.on("data", (data) => { output += data; });
    child.on("error", reject);
    child.on("close", (code) => {
      if (logPath) {
        fs.writeFileSync(logPath, output);
      }
      if (code === 0) {
        resolve(output);
      } else {
        reject(new Error(`Command failed (${code}): ${command} ${args.join(" ")}\n${output.slice(-2000)}`));
      }
    });
  });
}

// Run async task functions with at most `limit` running at once, preserving result order
export async function runLimited(tasks, limit) {
  const results = new Array(tasks.length);
  let next = 0;
  async function worker() {
    while (next < tasks.length) {
      const index = next++;
      results[index] = await tasks[index]();
    }
  }
  await Promise.all(Array.from({ length: Math.min(limit, tasks.length) }, worker));
  return results;
}

// The test mix's clips as { name, start, end } in seconds, from the track list
export function readClips(trackListPath, clipSeconds, crossfadeSeconds) {
  if (!fs.existsSync(trackListPath)) {
    return [];
  }
  const names = fs.readFileSync(trackListPath, "utf8").split("\n")
    .filter((line) => line.includes("|") && !line.trimStart().startsWith("#"))
    .map((line) => line.split("|")[0].trim().replace(/\.(flac|wav|mp3)$/, ""));
  const step = clipSeconds - crossfadeSeconds;
  return names.map((name, i) => ({ name, start: i * step, end: i * step + clipSeconds }));
}

// Scores of the frames of a compare summary that start within [startSeconds, endSeconds), such
// as one clip of the test mix (see the compare tool's summary JSON for each measure):
//   rmsDb               RMS of the frames' error above the threshold, in dB
//   totalNoiseToMaskDb  Energy average of the frames' band noise-to-mask ratios, in dB
//   distortedFraction   Fraction of frames with a band over its mask by more than 1.5 dB
//   bandwidthHz, referenceBandwidthHz  Mean audible bandwidth of the encoded and source audio,
//                       over frames where the source reaches past 8 kHz
//   lostBandwidthHz     Their difference
export function scoreFrames(summary, startSeconds = -Infinity, endSeconds = Infinity) {
  const { sampleRate, hopSize, firstFrameStartSample } = summary;
  let count = 0, squareSum = 0, noiseToMaskSum = 0, distortedSum = 0;
  let bandwidthCount = 0, bandwidthSum = 0, referenceSum = 0;
  summary.frameRmseDb.forEach((rmse, i) => {
    const seconds = (firstFrameStartSample + i * hopSize) / sampleRate;
    if (seconds < startSeconds || seconds >= endSeconds) {
      return;
    }
    ++count;
    squareSum += rmse * rmse;
    noiseToMaskSum += 10 ** (summary.frameNoiseToMaskDb[i] / 10);
    distortedSum += summary.frameDistortedFraction[i];
    if (summary.frameReferenceBandwidthHz[i] > 0) {
      ++bandwidthCount;
      bandwidthSum += summary.frameBandwidthHz[i];
      referenceSum += summary.frameReferenceBandwidthHz[i];
    }
  });
  if (count === 0) {
    return undefined;
  }
  const bandwidthHz = bandwidthCount > 0 ? bandwidthSum / bandwidthCount : undefined;
  const referenceBandwidthHz = bandwidthCount > 0 ? referenceSum / bandwidthCount : undefined;
  return {
    rmsDb: Math.sqrt(squareSum / count),
    totalNoiseToMaskDb: 10 * Math.log10(noiseToMaskSum / count),
    distortedFraction: distortedSum / count,
    bandwidthHz,
    referenceBandwidthHz,
    lostBandwidthHz: bandwidthCount > 0 ? referenceBandwidthHz - bandwidthHz : undefined,
  };
}

// The scoreFrames measures that grade quality, all lower is better
export const QUALITY_MEASURES = [
  { key: "rmsDb", title: "Error (RMS dB)" },
  { key: "totalNoiseToMaskDb", title: "Total noise-to-mask (dB)" },
  { key: "distortedFraction", title: "Distorted frames" },
  { key: "lostBandwidthHz", title: "Lost bandwidth (Hz)" },
];
