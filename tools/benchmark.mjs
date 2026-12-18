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

import { spawn } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const REPO_ROOT = path.dirname(path.dirname(fileURLToPath(import.meta.url)));

// Measurement models (compare --model). The first is the primary score, used for ranking
const METRICS = ["masking", "ath"];
const PRIMARY_METRIC = METRICS[0];

// Variants of this encoder
const OUR_ENCODERS = [
  { id: "ours_constant", name: "This encoder: constant bits, no masking", args: ["--constant-bits"] },
  { id: "ours_ath", name: "This encoder: bit allocation, absolute threshold only", args: ["--model", "ath"] },
  { id: "ours_masking", name: "This encoder: bit allocation, masking (default)", args: [] },
];

// Reference encodings, relative to the data directory. kind "atrac" is an ATRAC3 LP2 file
// decoded with this project's decoder, "pcm" is used as is.
const REFERENCES = [
  { id: "lame_cbr", name: "LAME 3.100 MP3, CBR 128 kbps", kind: "pcm", file: "codec_rendered/lame_3.100_cbr_128k.wav" },
  { id: "lame_vbr", name: "LAME 3.100 MP3, VBR quality 5", kind: "pcm", file: "codec_rendered/lame_3.100_vbr_qscale_5.wav" },
  { id: "sony_remote", name: "Sony LP2, remote encoder", kind: "atrac", file: "codec/atrac3_lp2_remote_encoder.wav" },
  { id: "atracdenc", name: "atracdenc LP2", kind: "atrac", file: "codec/atrac3disc_atracdenc.wav" },
];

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

// Run a command from the repository root, resolving with its combined output (rejects on failure)
function run(command, args, logPath) {
  return new Promise((resolve, reject) => {
    const child = spawn(command, args, { cwd: REPO_ROOT });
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
async function runLimited(tasks, limit) {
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

async function gitState() {
  try {
    const commit = (await run("git", ["rev-parse", "--short", "HEAD"])).trim();
    const dirty = (await run("git", ["status", "--porcelain", "--untracked-files=no"])).trim() !== "";
    return { commit, dirty };
  } catch {
    return { commit: "unknown", dirty: false };
  }
}

// The test mix's clips as { name, start, end } in seconds, from the track list
function readClips(trackListPath, clipSeconds, crossfadeSeconds) {
  if (!fs.existsSync(trackListPath)) {
    return [];
  }
  const names = fs.readFileSync(trackListPath, "utf8").split("\n")
    .filter((line) => line.includes("|") && !line.trimStart().startsWith("#"))
    .map((line) => line.split("|")[0].trim().replace(/\.(flac|wav|mp3)$/, ""));
  const step = clipSeconds - crossfadeSeconds;
  return names.map((name, i) => ({ name, start: i * step, end: i * step + clipSeconds }));
}

// Pick out the scores from a compare summary, adding per-clip scores (RMS of the frames that
// start in each clip)
function summarize(summary, clips) {
  const { frameRmseDb: frames, sampleRate, hopSize, firstFrameStartSample } = summary;
  const result = {};
  for (const key of ["overallRmseDb", "medianDb", "percentile95Db", "worstDb", "worstFrameSeconds",
    "encodedDelaySamples", "isEncodedInverted", "flutterDb", "flutterRegions"]) {
    result[key] = summary[key];
  }
  const clipDb = {};
  for (const clip of clips) {
    let sum = 0;
    let count = 0;
    frames.forEach((value, i) => {
      const seconds = (firstFrameStartSample + i * hopSize) / sampleRate;
      if (seconds >= clip.start && seconds < clip.end) {
        sum += value * value;
        ++count;
      }
    });
    if (count > 0) {
      clipDb[clip.name] = Math.sqrt(sum / count);
    }
  }
  const clipNames = Object.keys(clipDb);
  if (clipNames.length > 0) {
    const worst = clipNames.reduce((a, b) => (clipDb[b] > clipDb[a] ? b : a));
    result.worstClip = worst;
    result.worstClipDb = clipDb[worst];
    result.clipDb = clipDb;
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
    if (before === undefined) {
      return "";
    }
    const delta = score(id, metric) - before;
    return Math.abs(delta) >= 0.005 ? (delta > 0 ? "+" : "") + delta.toFixed(2) : "0";
  };

  const ranked = [...entryIds].sort((a, b) => score(a) - score(b));
  const lines = [];
  lines.push("# Encoder benchmark", "");
  lines.push(`${now}, commit ${commit}${dirty ? " (with uncommitted changes)" : ""}${args.label ? ", " + args.label : ""}`, "");
  lines.push(`Source: \`${args.source}\`. Scores are perceptual error in dB above the threshold (lower is better). ` +
    "**Overall** is the RMS of every 512-sample frame's error, which weights bad frames more than a plain average. " +
    "**Worst clip** is the worst 15-second clip of the mix by the same measure. " +
    "**Flutter** is how much the encoded level, relative to the source, jumps between successive 11.6 ms moments " +
    "(averaged over audible 172 Hz bands; **bass** is below 500 Hz), which the per-frame error can't see. " +
    `Ranked by the \`${PRIMARY_METRIC}\` metric.`, "");
  lines.push(`| Rank | Encoder | Overall | 95th pct | Worst clip | Worst frame | Flutter | Bass flutter | Overall (\`${METRICS[1]}\`) | Change | Encode time |`);
  lines.push("|---|---|---|---|---|---|---|---|---|---|---|");
  ranked.forEach((id, i) => {
    const r = results[id][PRIMARY_METRIC];
    const worstClip = r.worstClip ? `${r.worstClipDb.toFixed(2)} (${r.worstClip})` : "";
    const name = id.startsWith("ours_") ? `**${names[id]}**` : names[id];
    const seconds = results[id].encodeSeconds;
    lines.push(`| ${i + 1} | ${name} | ${r.overallRmseDb.toFixed(2)} | ${r.percentile95Db.toFixed(2)} | ${worstClip} | ` +
      `${r.worstDb.toFixed(1)} at ${formatTime(r.worstFrameSeconds)} | ${r.flutterDb.toFixed(2)} | ` +
      `${r.flutterRegions[0].flutterDb.toFixed(2)} | ${score(id, METRICS[1]).toFixed(2)} | ` +
      `${change(id, PRIMARY_METRIC)} | ${seconds ? seconds.toFixed(1) + " s" : ""} |`);
  });
  lines.push("");
  lines.push(`Change is the overall \`${PRIMARY_METRIC}\` score's change since the previous run` +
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
    lines.push(`## Clips (\`${PRIMARY_METRIC}\` overall per clip)`, "");
    lines.push(`| Clip | ${ranked.join(" | ")} |`);
    lines.push(`|---|${"---|".repeat(ranked.length)}`);
    for (const clip of clips) {
      const row = ranked.map((id) => results[id][PRIMARY_METRIC].clipDb?.[clip.name]);
      lines.push(`| ${clip.name} | ${row.map((v) => (v === undefined ? "" : v.toFixed(2))).join(" | ")} |`);
    }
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
