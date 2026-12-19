#!/usr/bin/env node
// Benchmark this encoder against reference codecs, and track the results over time.
//
// Encodes the test mix with each variant of this encoder, decodes it (and the reference ATRAC
// files) with this project's decoder, measures every result against the lossless source with the
// compare tool, then writes a report and appends the scores to a history file.
//
// Usage (from anywhere; paths are relative to the repository root):
//   tools/benchmark.mjs [--label "what changed"] [--no-build] [--jobs N]
//   tools/benchmark.mjs --help
//
// Outputs go to data_local/benchmark/ by default:
//   report.md        The latest report (also printed)
//   history.jsonl    One line per run, used for the "change since last run" column
//   encoded/         This encoder's LP2 files, and every decoded file (for listening)
//   summaries/       The compare tool's summary JSON for each result
//   logs/            Each tool's output

import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { Spreadsheet } from "./Spreadsheet.mjs";
import {
  METRICS, OUR_ENCODERS, PRIMARY_METRIC, REFERENCES, REPO_ROOT, readClips, run, runLimited, scoreFrames,
} from "./benchmarkCommon.mjs";

// Targets for our default variant to beat, best first
const TARGETS = ["lame_cbr", "lame_vbr", "sony_remote", "atracdenc"];
const OUR_DEFAULT = "ours_masking";

// Expected ranking by the primary score, worst first
const EXPECTED_ORDER = ["ours_constant", "atracdenc", "ours_masking"];

const OPTIONS = {
  source: { default: "unused/data/test_mix_44100_16bit.wav", help: "Lossless source WAV" },
  "data-dir": { default: "unused/data", help: "Directory holding the reference encodings" },
  out: { default: "data_local/benchmark", help: "Output directory" },
  "track-list": { default: "evaluation/track_list.txt", help: "Clips in the test mix" },
  "clip-seconds": { default: 15, number: true, help: "Length of each clip in the mix" },
  "crossfade-seconds": { default: 0.05, number: true, help: "Crossfade between clips" },
  label: { default: "", help: "Note stored with this run in the history" },
  "no-build": { default: false, flag: true, help: "Skip running make" },
  jobs: { default: Math.max(1, Math.floor(os.availableParallelism() / 2)), number: true, help: "Parallel jobs" },
};

function parseArgs(argv) {
  const result = {};
  for (const [key, option] of Object.entries(OPTIONS)) {
    result[key] = option.default;
  }
  for (let i = 0; i < argv.length; ++i) {
    const arg = argv[i];
    if (arg === "-h" || arg === "--help") {
      console.log("Usage: tools/benchmark.mjs [options]\n");
      for (const [key, option] of Object.entries(OPTIONS)) {
        const value = option.flag ? "" : " <value>";
        console.log(`  --${key}${value}`.padEnd(30) + `${option.help}` +
          (option.flag ? "" : ` (default: ${JSON.stringify(option.default)})`));
      }
      process.exit(0);
    }
    const key = arg.replace(/^--/, "");
    const option = OPTIONS[key];
    if (!arg.startsWith("--") || !option) {
      fail(`Unknown argument: ${arg} (see --help)`);
    }
    if (option.flag) {
      result[key] = true;
    } else {
      if (i + 1 >= argv.length) {
        fail(`Missing value for ${arg}`);
      }
      const value = argv[++i];
      result[key] = option.number ? Number(value) : value;
      if (option.number && Number.isNaN(result[key])) {
        fail(`Invalid number for ${arg}: ${value}`);
      }
    }
  }
  return result;
}

function fail(message) {
  console.error(message);
  process.exit(1);
}

async function gitState() {
  try {
    const commit = (await run("git", ["rev-parse", "--short", "HEAD"])).trim();
    const dirty = (await run("git", ["status", "--porcelain", "--untracked-files=no"])).trim() !== "";
    return { commit, dirty };
  } catch {
    return { commit: "unknown", dirty: false };
  }
}

// Pick out the scores from a compare summary, adding each clip's scores (see scoreFrames)
function summarize(summary, clips) {
  const result = {};
  for (const key of ["overallRmseDb", "medianDb", "percentile95Db", "worstDb", "worstFrameSeconds",
    "totalNoiseToMaskDb", "distortedFrameFraction", "bandwidthHz", "referenceBandwidthHz",
    "encodedDelaySamples", "isEncodedInverted", "flutterDb", "flutterRegions"]) {
    result[key] = summary[key];
  }
  const clipScores = {};
  for (const clip of clips) {
    const scores = scoreFrames(summary, clip.start, clip.end);
    if (scores) {
      clipScores[clip.name] = scores;
    }
  }
  const clipNames = Object.keys(clipScores);
  if (clipNames.length > 0) {
    const worst = clipNames.reduce((a, b) => (clipScores[b].rmsDb > clipScores[a].rmsDb ? b : a));
    result.worstClip = worst;
    result.worstClipDb = clipScores[worst].rmsDb;
    result.clipScores = clipScores;
  }
  return result;
}

function formatTime(seconds) {
  const minutes = Math.floor(seconds / 60);
  return `${minutes}:${(seconds - minutes * 60).toFixed(1).padStart(4, "0")}`;
}

function formatNow() {
  const d = new Date();
  const pad = (n) => String(n).padStart(2, "0");
  return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}`;
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  const fromRoot = (p) => path.resolve(REPO_ROOT, p);

  const outDir = fromRoot(args.out);
  const encodedDir = path.join(outDir, "encoded");
  const summaryDir = path.join(outDir, "summaries");
  const logDir = path.join(outDir, "logs");
  for (const dir of [encodedDir, summaryDir, logDir]) {
    fs.mkdirSync(dir, { recursive: true });
  }
  const source = fromRoot(args.source);
  for (const file of [source, ...REFERENCES.map((r) => fromRoot(path.join(args["data-dir"], r.file)))]) {
    if (!fs.existsSync(file)) {
      fail(`Missing input file: ${path.relative(REPO_ROOT, file)}`);
    }
  }

  if (!args["no-build"]) {
    console.log("Building...");
    await run("make", ["-j", String(os.availableParallelism())]);
  }

  // Encode with each variant, and decode everything ATRAC to PCM
  const decoded = {};
  const encodeSeconds = {};
  const decodeTasks = [
    ...OUR_ENCODERS.map((entry) => async () => {
      const lp2 = path.join(encodedDir, `${entry.id}_lp2.wav`);
      const pcm = path.join(encodedDir, `${entry.id}_decoded.wav`);
      const output = await run("./encoder", ["-i", source, "-o", lp2, ...entry.args],
        path.join(logDir, `${entry.id}_encode.txt`));
      const match = output.match(/Encoded [0-9.]+ seconds audio in ([0-9.]+) seconds/);
      await run("./decoder", ["-i", lp2, "-o", pcm], path.join(logDir, `${entry.id}_decode.txt`));
      decoded[entry.id] = pcm;
      if (match) {
        encodeSeconds[entry.id] = Number(match[1]);
      }
    }),
    ...REFERENCES.map((entry) => async () => {
      const file = fromRoot(path.join(args["data-dir"], entry.file));
      if (entry.kind === "pcm") {
        decoded[entry.id] = file;
        return;
      }
      const pcm = path.join(encodedDir, `${entry.id}_decoded.wav`);
      await run("./decoder", ["-i", file, "-o", pcm], path.join(logDir, `${entry.id}_decode.txt`));
      decoded[entry.id] = pcm;
    }),
  ];
  console.log("Encoding and decoding...");
  await runLimited(decodeTasks, args.jobs);

  // Measure every result with every metric
  console.log("Measuring...");
  const clips = readClips(fromRoot(args["track-list"]), args["clip-seconds"], args["crossfade-seconds"]);
  const results = {};
  const entryIds = [...OUR_ENCODERS, ...REFERENCES].map((e) => e.id);
  const measureTasks = entryIds.flatMap((id) => METRICS.map((metric) => async () => {
    const summaryPath = path.join(summaryDir, `${id}_${metric}.json`);
    await run("./compare", ["-l", source, "-e", decoded[id], "--model", metric,
      "--auto-align", "--summary-json", summaryPath], path.join(logDir, `${id}_${metric}_compare.txt`));
    const summary = JSON.parse(fs.readFileSync(summaryPath, "utf8"));
    results[id] ??= {};
    results[id][metric] = summarize(summary, clips);
  }));
  await runLimited(measureTasks, args.jobs);
  for (const [id, seconds] of Object.entries(encodeSeconds)) {
    results[id].encodeSeconds = seconds;
  }

  // Compare with the previous run
  const historyPath = path.join(outDir, "history.jsonl");
  let previous = null;
  if (fs.existsSync(historyPath)) {
    const lines = fs.readFileSync(historyPath, "utf8").split("\n").filter((line) => line.trim());
    if (lines.length > 0) {
      previous = JSON.parse(lines[lines.length - 1]);
    }
  }

  const { commit, dirty } = await gitState();
  const now = formatNow();
  const names = Object.fromEntries([...OUR_ENCODERS, ...REFERENCES].map((e) => [e.id, e.name]));
  const score = (id, metric = PRIMARY_METRIC) => results[id][metric].overallRmseDb;
  const change = (id, metric) => {
    const before = previous?.results?.[id]?.[metric]?.overallRmseDb;
    return before === undefined ? undefined : score(id, metric) - before;
  };

  const ranked = [...entryIds].sort((a, b) => score(a) - score(b));
  const lines = [];
  lines.push("# Encoder benchmark", "");
  lines.push(`${now}, commit ${commit}${dirty ? " (with uncommitted changes)" : ""}${args.label ? ", " + args.label : ""}`, "");
  lines.push(`Source: \`${args.source}\`. Ranked by the \`${PRIMARY_METRIC}\` measurement, which ` +
    "takes its thresholds from PEAQ's ear model rather than this encoder's own, so it can't reward an " +
    "encoder for agreeing with itself; tools/peaq.mjs checks how well each measure tracks PEAQ's ratings. " +
    "Lower is better except for bandwidth.", "");
  lines.push("- **Error**: RMS over every 512-sample frame of the error above the threshold, in dB " +
    "(bad frames weigh more than in a plain average). **Worst clip** is the worst 15-second clip by the same measure.");
  lines.push("- **Noise-to-mask**: the coding noise over the masking threshold in quarter-Bark bands, " +
    "energy-averaged over bands and frames, in dB (PEAQ's TotalNMR).");
  lines.push("- **Distorted**: the share of frames where some band's noise is more than 1.5 dB over " +
    "its threshold (PEAQ's RelDistFrames).");
  lines.push("- **Bandwidth**: the average highest frequency the decoded audio reaches 5 dB above the " +
    "threshold of hearing, in kHz, over frames where the source reaches past 8 kHz (in brackets: the source's).");
  lines.push("- **Flutter**: how much the encoded level, relative to the source, jumps between successive " +
    "11.6 ms moments, averaged over audible 172 Hz bands; **bass** is below 500 Hz.");
  lines.push(`- **Own-model error**: the error measured with this encoder's own \`${METRICS[1]}\` model, for diagnosis.`, "");
  const ranking = new Spreadsheet([
    { title: "Rank", precision: 0 },
    "Encoder",
    "Error",
    "Noise-to-mask",
    { title: "Distorted (%)", precision: 1 },
    "Bandwidth (kHz)",
    "Worst clip",
    "Worst frame",
    "Flutter",
    "Bass flutter",
    "Own-model error",
    { title: "Change", signed: true },
    { title: "Encode time (s)", precision: 1 },
  ]);
  ranked.forEach((id, i) => {
    const r = results[id][PRIMARY_METRIC];
    ranking.addRow([
      i + 1,
      id.startsWith("ours_") ? `**${names[id]}**` : names[id],
      r.overallRmseDb,
      r.totalNoiseToMaskDb,
      100 * r.distortedFrameFraction,
      `${(r.bandwidthHz / 1000).toFixed(2)} (${(r.referenceBandwidthHz / 1000).toFixed(2)})`,
      r.worstClip ? `${r.worstClipDb.toFixed(2)} (${r.worstClip})` : undefined,
      `${r.worstDb.toFixed(1)} at ${formatTime(r.worstFrameSeconds)}`,
      r.flutterDb,
      r.flutterRegions[0].flutterDb,
      score(id, METRICS[1]),
      change(id, PRIMARY_METRIC),
      results[id].encodeSeconds,
    ]);
  });
  lines.push(...ranking.toMarkdownLines());
  lines.push("");
  lines.push(`Change is the \`${PRIMARY_METRIC}\` error's change since the previous run` +
    (previous ? ` (${previous.time}, commit ${previous.commit}).` : " (none yet)."), "");

  lines.push("## Targets", "");
  const ours = score(OUR_DEFAULT);
  for (const target of TARGETS) {
    const theirs = score(target);
    lines.push(`- ${names[target]}: ${ours < theirs ? "beats" : "behind"} by ${Math.abs(ours - theirs).toFixed(2)} dB ` +
      `(${ours.toFixed(2)} vs ${theirs.toFixed(2)})`);
  }
  lines.push("");
  const actual = [...EXPECTED_ORDER].sort((a, b) => score(b) - score(a));
  const holds = actual.every((id, i) => id === EXPECTED_ORDER[i]);
  lines.push(`Expected order, worst to best: ${EXPECTED_ORDER.map((id) => names[id]).join(" < ")}. ` +
    (holds ? "Holds." : `**Doesn't hold**; actual: ${actual.map((id) => names[id]).join(" < ")}.`), "");

  if (clips.length > 0) {
    lines.push(`## Clips (\`${PRIMARY_METRIC}\` error per clip)`, "");
    const clipTable = new Spreadsheet(["Clip", ...ranked]);
    for (const clip of clips) {
      clipTable.addRow([clip.name, ...ranked.map((id) => results[id][PRIMARY_METRIC].clipScores?.[clip.name]?.rmsDb)]);
    }
    lines.push(...clipTable.toMarkdownLines());
    lines.push("");
  }

  const report = lines.join("\n");
  fs.writeFileSync(path.join(outDir, "report.md"), report);
  fs.appendFileSync(historyPath, JSON.stringify({
    time: now, commit, dirty, label: args.label, source: args.source, results,
  }) + "\n");
  console.log("\n" + report);
}

main().catch((error) => fail(error.message));
