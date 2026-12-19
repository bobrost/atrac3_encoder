#!/usr/bin/env node
// Rate the benchmark's decoded files with PEAQ (ITU-R BS.1387, basic version), an established
// objective measure of perceived audio quality that is independent of this project's own
// psychoacoustic model, so it can't reward an encoder for matching that model.
//
// Run tools/benchmark.mjs first: this uses its decoded files, and the delay and polarity it found
// for each. Every clip of the test mix is rated separately: both the source and the decoded clip
// are cut out (skipping the crossfades), aligned, resampled to the 48 kHz PEAQ requires, and
// rated with peaqb.
//
// PEAQ's Objective Difference Grade (ODG) runs from 0 (difference imperceptible) through -1
// (perceptible, not annoying), -2 (slightly annoying) and -3 (annoying) to -4 (very annoying).
// Higher is better. Its Distortion Index (DI) is the same judgment before mapping to that scale,
// and still separates results where the ODG has flattened out near -4.
//
// It also checks how well each of the benchmark's own measures agrees with PEAQ, clip by clip and
// in ranking the encoders, so a change to those measures can be judged by whether it tracks PEAQ
// better (PEAQ is itself only an approximation of listening tests, so listen too).
//
// Usage: tools/peaq.mjs [--jobs N] [--peaqb path] [--ffmpeg path]
// Writes data_local/benchmark/peaq.md (also printed) and peaq.json.

import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { Spreadsheet } from "./Spreadsheet.mjs";
import {
  METRICS, OUR_ENCODERS, PRIMARY_METRIC, QUALITY_MEASURES, REFERENCES, REPO_ROOT, readClips, run, runLimited,
  scoreFrames,
} from "./benchmarkCommon.mjs";

const PEAQ_SAMPLE_RATE = 48000;

// A tool from PATH, or else from ~/bin
function findTool(name) {
  for (const dir of (process.env.PATH ?? "").split(path.delimiter)) {
    if (dir && fs.existsSync(path.join(dir, name))) {
      return path.join(dir, name);
    }
  }
  return path.join(os.homedir(), "bin", name);
}

const OPTIONS = {
  source: { default: "unused/data/test_mix_44100_16bit.wav", help: "Lossless source WAV" },
  "data-dir": { default: "unused/data", help: "Directory holding the reference encodings" },
  out: { default: "data_local/benchmark", help: "The benchmark's output directory" },
  "track-list": { default: "evaluation/track_list.txt", help: "Clips in the test mix" },
  "clip-seconds": { default: 15, number: true, help: "Length of each clip in the mix" },
  "crossfade-seconds": { default: 0.05, number: true, help: "Crossfade between clips" },
  peaqb: { default: findTool("peaqb"), help: "peaqb executable" },
  ffmpeg: { default: findTool("ffmpeg"), help: "ffmpeg executable (for cutting and resampling)" },
  jobs: { default: Math.max(1, os.availableParallelism() - 1), number: true, help: "Parallel jobs" },
};

function parseArgs(argv) {
  const result = Object.fromEntries(Object.entries(OPTIONS).map(([key, option]) => [key, option.default]));
  for (let i = 0; i < argv.length; ++i) {
    const key = argv[i].replace(/^--/, "");
    if (key === "help" || key === "h" || !(key in OPTIONS)) {
      console.log("Usage: tools/peaq.mjs [options]\n");
      for (const [name, option] of Object.entries(OPTIONS)) {
        console.log(`  --${name}`.padEnd(22) + `${option.help} (default: ${option.default})`);
      }
      process.exit(key === "help" || key === "h" ? 0 : 1);
    }
    result[key] = OPTIONS[key].number ? Number(argv[++i]) : argv[++i];
  }
  return result;
}

// Pearson correlation of two equal-length arrays
function pearson(a, b) {
  const n = a.length;
  const meanA = a.reduce((sum, v) => sum + v, 0) / n;
  const meanB = b.reduce((sum, v) => sum + v, 0) / n;
  let ab = 0, aa = 0, bb = 0;
  for (let i = 0; i < n; ++i) {
    ab += (a[i] - meanA) * (b[i] - meanB);
    aa += (a[i] - meanA) ** 2;
    bb += (b[i] - meanB) ** 2;
  }
  return aa > 0 && bb > 0 ? ab / Math.sqrt(aa * bb) : 0;
}

// Ranks of an array's values (ties take their average rank)
function ranks(values) {
  const order = values.map((v, i) => [v, i]).sort((x, y) => x[0] - y[0]);
  const result = new Array(values.length);
  for (let start = 0; start < order.length;) {
    let end = start;
    while (end + 1 < order.length && order[end + 1][0] === order[start][0]) ++end;
    for (let k = start; k <= end; ++k) result[order[k][1]] = (start + end) / 2;
    start = end + 1;
  }
  return result;
}

// Spearman rank correlation: how well the two orderings agree, ignoring the scale of the values
const spearman = (a, b) => pearson(ranks(a), ranks(b));

// Cut [startSample, startSample + numSamples) from a 44.1 kHz file, optionally inverting it, and
// write it resampled to 48 kHz 16-bit
function cutClip(ffmpeg, input, startSample, numSamples, isInverted, output) {
  const filters = [`atrim=start_sample=${startSample}:end_sample=${startSample + numSamples}`];
  if (isInverted) {
    filters.push("volume=-1");
  }
  filters.push(`aresample=${PEAQ_SAMPLE_RATE}:resampler=soxr`);
  return run(ffmpeg, ["-v", "error", "-y", "-i", input, "-af", filters.join(","), "-c:a", "pcm_s16le", output]);
}

// Rate one test clip against its reference. peaqb writes a file named "analized" into its working
// directory, so each run gets its own
async function ratePeaq(peaqb, reference, test, workDir) {
  fs.mkdirSync(workDir, { recursive: true });
  const output = await run(peaqb, ["-r", reference, "-t", test], null, workDir);
  const odg = output.match(/ODG:\s*(-?[0-9.]+)/g);
  const di = output.match(/DI:\s*(-?[0-9.]+)/g);
  if (!odg || !di) {
    throw new Error(`No PEAQ result for ${test}`);
  }
  // The last values printed are the result for the whole file
  return {
    odg: Number(odg[odg.length - 1].split(":")[1]),
    di: Number(di[di.length - 1].split(":")[1]),
  };
}

// How well each of the benchmark's measures, with each measurement model, agrees with PEAQ: per
// clip over every encoding (Spearman and Pearson against the ODG), and in ranking the encodings by
// their mean over clips (Spearman against the mean ODG). Measures are lower-is-better and ODG
// higher-is-better, so the correlations are negated: 1 is perfect agreement, 0 none, below 0 backwards
function agreementLines(entries, clips, ratings, outDir) {
  const table = new Spreadsheet(["Model", "Measure", "Per clip (Spearman)", "Per clip (Pearson)", "Encoder ranking"]);
  for (const metric of METRICS) {
    const summaries = entries.map((entry) => {
      const summaryPath = path.join(outDir, "summaries", `${entry.id}_${metric}.json`);
      return fs.existsSync(summaryPath) ? JSON.parse(fs.readFileSync(summaryPath, "utf8")) : null;
    });
    if (summaries.some((summary) => !summary?.frameNoiseToMaskDb)) {
      continue;
    }
    for (const measure of QUALITY_MEASURES) {
      const clipValues = [], clipOdgs = [], encoderMeans = [], encoderOdgs = [];
      entries.forEach((entry, e) => {
        const values = [];
        clips.forEach((clip) => {
          const value = scoreFrames(summaries[e], clip.start, clip.end)?.[measure.key];
          if (value !== undefined) {
            values.push(value);
            clipValues.push(value);
            clipOdgs.push(ratings[entry.id][clip.index].odg);
          }
        });
        encoderMeans.push(values.reduce((sum, v) => sum + v, 0) / values.length);
        encoderOdgs.push(ratings[entry.id].reduce((sum, r) => sum + r.odg, 0) / ratings[entry.id].length);
      });
      table.addRow([`\`${metric}\``, measure.title, -spearman(clipValues, clipOdgs),
        -pearson(clipValues, clipOdgs), -spearman(encoderMeans, encoderOdgs)]);
    }
  }
  return [
    "## Agreement of our measures with PEAQ", "",
    "Correlation of each benchmark measure with PEAQ's ODG: per clip over every encoding, and in " +
    "ranking the encodings by their mean over clips. 1 is perfect agreement, 0 none, negative is backwards. " +
    "Prefer the measures that agree best, and keep in mind that PEAQ itself only approximates listeners.", "",
    ...table.toMarkdownLines(), "",
  ];
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  const fromRoot = (p) => path.resolve(REPO_ROOT, p);
  const outDir = fromRoot(args.out);
  const clipDir = path.join(outDir, "peaq_clips");
  const workDir = path.join(outDir, "peaq_work");
  for (const tool of [args.peaqb, args.ffmpeg]) {
    if (!fs.existsSync(tool)) {
      console.error(`Missing tool: ${tool}`);
      process.exit(1);
    }
  }

  // Each encoding's decoded file, and the delay and polarity the benchmark's compare run found
  const entries = [...OUR_ENCODERS, ...REFERENCES].map((entry) => {
    const decoded = entry.kind === "pcm" ? fromRoot(path.join(args["data-dir"], entry.file)) :
      path.join(outDir, "encoded", `${entry.id}_decoded.wav`);
    const summaryPath = path.join(outDir, "summaries", `${entry.id}_${PRIMARY_METRIC}.json`);
    if (!fs.existsSync(decoded) || !fs.existsSync(summaryPath)) {
      console.error(`Missing ${path.relative(REPO_ROOT, decoded)} or its summary: run tools/benchmark.mjs first`);
      process.exit(1);
    }
    const summary = JSON.parse(fs.readFileSync(summaryPath, "utf8"));
    return {
      ...entry,
      decoded,
      delaySamples: summary.encodedDelaySamples ?? 0,
      isInverted: summary.isEncodedInverted ?? false,
      ourMetricDb: summary.overallRmseDb,
    };
  });

  // Clips, skipping the crossfade at each end
  const sampleRate = 44100;
  const clips = readClips(fromRoot(args["track-list"]), args["clip-seconds"], args["crossfade-seconds"])
    .map((clip, i) => {
      const start = Math.round((clip.start + args["crossfade-seconds"]) * sampleRate);
      const end = Math.round((clip.end - args["crossfade-seconds"]) * sampleRate);
      return { ...clip, index: i, startSample: start, numSamples: end - start };
    });
  if (clips.length === 0) {
    console.error("No clips: check --track-list");
    process.exit(1);
  }

  console.log(`Cutting ${clips.length} clips for ${entries.length} encodings...`);
  fs.mkdirSync(clipDir, { recursive: true });
  const referencePath = (clip) => path.join(clipDir, `source_${clip.index}.wav`);
  const testPath = (entry, clip) => path.join(clipDir, `${entry.id}_${clip.index}.wav`);
  await runLimited([
    ...clips.map((clip) => () => cutClip(args.ffmpeg, fromRoot(args.source), clip.startSample,
      clip.numSamples, false, referencePath(clip))),
    ...entries.flatMap((entry) => clips.map((clip) => () => cutClip(args.ffmpeg, entry.decoded,
      clip.startSample + entry.delaySamples, clip.numSamples, entry.isInverted, testPath(entry, clip)))),
  ], args.jobs);

  console.log(`Rating ${entries.length * clips.length} clips with PEAQ (${args.jobs} at a time)...`);
  const ratings = {};
  let done = 0;
  await runLimited(entries.flatMap((entry) => clips.map((clip) => async () => {
    const rating = await ratePeaq(args.peaqb, referencePath(clip), testPath(entry, clip),
      path.join(workDir, `${entry.id}_${clip.index}`));
    (ratings[entry.id] ??= [])[clip.index] = rating;
    process.stdout.write(`\r  ${++done} of ${entries.length * clips.length}`);
  })), args.jobs);
  process.stdout.write("\n");
  fs.rmSync(workDir, { recursive: true, force: true });

  // Summaries: the mean over clips, and the worst clip
  const mean = (values) => values.reduce((sum, v) => sum + v, 0) / values.length;
  const results = entries.map((entry) => {
    const clipRatings = ratings[entry.id];
    const worst = clipRatings.reduce((w, r, i) => (r.odg < clipRatings[w].odg ? i : w), 0);
    return {
      id: entry.id,
      name: entry.name,
      meanOdg: mean(clipRatings.map((r) => r.odg)),
      meanDi: mean(clipRatings.map((r) => r.di)),
      worstOdg: clipRatings[worst].odg,
      worstClip: clips[worst].name,
      ourMetricDb: entry.ourMetricDb,
      clips: clipRatings,
    };
  }).sort((a, b) => b.meanOdg - a.meanOdg);

  const lines = ["# PEAQ ratings", ""];
  lines.push("PEAQ basic version (peaqb), per 15-second clip of the test mix at 48 kHz. " +
    "**ODG** is the Objective Difference Grade: 0 imperceptible, -1 perceptible but not annoying, " +
    "-2 slightly annoying, -3 annoying, -4 very annoying (higher is better). **DI** is the Distortion " +
    `Index behind it (higher is better). **Our error** is the benchmark's \`${PRIMARY_METRIC}\` error, in dB ` +
    "(lower is better), for comparison.", "");
  const ranking = new Spreadsheet([
    { title: "Rank", precision: 0 }, "Encoder", "Mean ODG", "Mean DI", "Worst ODG", "Worst clip",
    "Our error (dB)",
  ]);
  results.forEach((r, i) => ranking.addRow([
    i + 1, r.id.startsWith("ours_") ? `**${r.name}**` : r.name, r.meanOdg, r.meanDi, r.worstOdg,
    r.worstClip, r.ourMetricDb,
  ]));
  lines.push(...ranking.toMarkdownLines(), "");

  lines.push(...agreementLines(entries, clips, ratings, outDir));

  lines.push("## ODG per clip", "");
  const perClip = new Spreadsheet(["Clip", ...results.map((r) => r.id)]);
  clips.forEach((clip) => perClip.addRow([clip.name, ...results.map((r) => r.clips[clip.index].odg)]));
  lines.push(...perClip.toMarkdownLines(), "");

  const report = lines.join("\n");
  fs.writeFileSync(path.join(outDir, "peaq.md"), report);
  fs.writeFileSync(path.join(outDir, "peaq.json"), JSON.stringify({ clips, results }, null, 2));
  console.log("\n" + report);
}

main().catch((error) => {
  console.error(error.message);
  process.exit(1);
});
