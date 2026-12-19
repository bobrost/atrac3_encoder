#include <stdexcept>
#include <string>

#include "evaluation/Evaluation.h"
#include "util/Logging.h"
#include "util/CommandLineOptionsParser.h"

namespace {
  constexpr const char* kLogCategory = "CompareWav";
}

// Compare quality between two files: a lossless target and a lossy encoded comparison
struct EvaluationOptions {
  std::string originalFilename; // Lossless source audio
  std::string encodedFilename; // Lossy comparison audio
  std::string fftSizeArg = "512";
  std::string overlapArg = "0.5";
  std::string referenceSplDbArg = "96.0";
  std::string modelArg = "masking";
  std::string outputJsonFilename; // Optional, see --output-json
  std::string summaryJsonFilename; // Optional, see --summary-json
  std::string delayArg; // Optional, see --delay
  bool autoAlign = false;
  LogLevel logLevel = LogLevel::Info;
};

bool parseCommandLineOptions(EvaluationOptions& options, int argn, char** argv) {
  CommandLineOptionsParser optionsParser;
  optionsParser.add({"-l","--lossless"}, options.originalFilename, "Select the lossless target .wav file (uncompressed PCM)");
  optionsParser.add({"-e","--encoded"}, options.encodedFilename, "Select the lossy encoded .wav file to evaluate (uncompressed PCM)");
  optionsParser.add({"--fft-size"}, options.fftSizeArg, "Analysis frame size in samples (default 512)");
  optionsParser.add({"--overlap"}, options.overlapArg, "Fraction of each analysis frame that overlaps the next, e.g. 0.5 for 50% (default 0.5)");
  optionsParser.add({"--reference-spl"}, options.referenceSplDbArg, "Assumed dB SPL of a 0 dBFS full-scale signal (default 96.0)");
  optionsParser.add({"--model"}, options.modelArg,
    "Perceptual thresholds to measure error against: 'masking' (default; the absolute threshold of "
    "hearing plus masking by the source signal), 'peaq' (PEAQ's ear model mask, independent of the "
    "encoder's model) or 'ath' (the absolute threshold of hearing only)");
  optionsParser.add({"-o","--output-json"}, options.outputJsonFilename,
    "Write full per-frame spectrum/error data as JSON to this file (viewable with tools/wav_compare_viewer.html)");
  optionsParser.add({"--summary-json"}, options.summaryJsonFilename,
    "Write a compact JSON summary (overall, median, 95th percentile, worst, and each frame's error) to this file");
  optionsParser.add({"--delay"}, options.delayArg,
    "Delay of the encoded audio in samples (encoded sample i + delay lines up with source sample i)");
  optionsParser.add({"--auto-align"}, [&](){options.autoAlign = true;},
    "Find the encoded audio's delay automatically by cross-correlation (overrides --delay)");
  optionsParser.add({"-q","--quiet"}, [&](){options.logLevel = LogLevel::None;}, "No logging");
  optionsParser.add({"--info"}, [&](){options.logLevel = LogLevel::Info;}, "Info level logging (default)");
  optionsParser.add({"-v","--verbose"}, [&](){options.logLevel = LogLevel::Verbose;}, "Verbose logging");
  optionsParser.add({"-d","--debug"}, [&](){options.logLevel = LogLevel::Debug;}, "Debug level logging (all log messages)");
  if (argn == 1 || !optionsParser.parse(argn, argv)) {
    optionsParser.printHelp();
    return false;
  }
  if (options.originalFilename.empty() || options.encodedFilename.empty()) {
    LogError(kLogCategory, "Both --lossless and --encoded input files are required");
    optionsParser.printHelp();
    return false;
  }
  return true;
}

/*
Per frame:

dB of error above absolute threshold of hearing (though ignores perceptual masking)
perceptual_error[f] = max(0, abs(dB_original[f] - dB_encoded[f]) - masking_threshold[f])

*/

void logDebugBinInfo(const Evaluation::PerceptualComparisonResult& result) {
  const int frameIndex = 910;
  const int binIndex = 5;
  if (frameIndex >= static_cast<int>(result.frames.size())) {
    return;
  }
  const Evaluation::FramePerceptualError& frame = result.frames[frameIndex];
  // Per-bin spectrums are only stored when JSON output was requested
  if (binIndex >= static_cast<int>(frame.errorDb.size())) {
    return;
  }

  LogInfo(kLogCategory, "Bin %d, frequency %0.02f Hz, threshold %0.01f db SPL, signal %0.01f dB SPL, encoded %0.01f dB SPL, error %0.01f dB",
    binIndex, result.frequenciesHz[binIndex],
    result.thresholdDbSpl[binIndex],
    frame.sourceDbSpl[binIndex],
    frame.encodedDbSpl[binIndex],
    frame.errorDb[binIndex]
  );
}
/*
void debugBinError() {

      float computeFftBinErrorDb(
      const float sourceReal, const float sourceImag,
      const float encodedReal, const float encodedImag,
      const float thresholdDbSpl, const float fullScaleDbSpl) {
      // get magnitude of the complex error vector
      const float errMagnitude = calculateMagnitude(encodedReal - sourceReal, encodedImag - sourceImag);
      // convert linear amplitude to dBFS
      const float errDbFS = 20.0f * std::log10f(std::max(errMagnitude, kMinLinearMagnitudeDifference)); // negative value
      // offset to convert from dBFS to dB SPL
      const float errDbSpl = errDbFS + fullScaleDbSpl;
      return (errDbSpl - thresholdDbSpl);
    }
return 0;

}
*/

int main(int argn, char** argv) {
  PrintfLogger logger;
  logger.setLevel(LogLevel::Info);
  ILogger::Set(&logger);

//  debugBinError();
//  return 0;

  // Set up initial options, and parse command line flags
  EvaluationOptions options;
  if (!parseCommandLineOptions(options, argn, argv)) {
    return -1;
  }
  logger.setLevel(options.logLevel);

  Evaluation::PerceptualComparisonOptions comparisonOptions;
  Psychoacoustics::LoudnessCalibration calibration;
  try {
    comparisonOptions.fftSize = std::stoi(options.fftSizeArg);
    comparisonOptions.overlapFraction = std::stof(options.overlapArg);
    calibration.fullScaleDbSpl = std::stof(options.referenceSplDbArg);
    if (!options.delayArg.empty()) {
      comparisonOptions.encodedDelaySamples = std::stoi(options.delayArg);
    }
  } catch (const std::exception&) {
    LogError(kLogCategory, "Invalid numeric value for --fft-size, --overlap, --reference-spl, or --delay");
    return -1;
  }
  Psychoacoustics::PsychoacousticModelType modelType;
  if (!Psychoacoustics::parseModelTypeName(options.modelArg, modelType)) {
    LogError(kLogCategory, "Unknown --model: %s (expected 'masking', 'peaq' or 'ath')", options.modelArg.c_str());
    return -1;
  }
  comparisonOptions.storePerBinSpectrums = !options.outputJsonFilename.empty();
  comparisonOptions.autoAlign = options.autoAlign;

  LogInfo(kLogCategory, "Comparing lossless '%s' against encoded '%s' (fftSize=%d, overlap=%.0f%%, model=%s)",
    options.originalFilename.c_str(), options.encodedFilename.c_str(),
    comparisonOptions.fftSize, comparisonOptions.overlapFraction * 100.0f,
    Psychoacoustics::getModelTypeName(modelType));

  Evaluation::PerceptualComparisonResult result;
  if (!Evaluation::perceptuallyCompareWavFiles(options.originalFilename, options.encodedFilename,
      comparisonOptions, modelType, calibration, result)) {
    LogError(kLogCategory, "Comparison failed");
    return -1;
  }

  /*
  for (const Evaluation::FramePerceptualError& frame : result.frames) {
    double timeSeconds = result.sampleRate > 0 ?
      static_cast<double>(frame.startSample) / static_cast<double>(result.sampleRate) : 0.0;
      LogInfo(kLogCategory, "Frame %d (t=%.3fs): %.2f dB perceptual error (rMSE)",
        frame.frameIndex, timeSeconds, frame.rmseDb);
  }
  */
  logDebugBinInfo(result);

  Evaluation::logComparisonSummary(result, kLogCategory);

  if (!options.summaryJsonFilename.empty()) {
    if (!Evaluation::writeComparisonSummaryJson(result, options.summaryJsonFilename)) {
      LogError(kLogCategory, "Failed to write summary JSON to %s", options.summaryJsonFilename.c_str());
      return -1;
    }
  }

  if (!options.outputJsonFilename.empty()) {
    if (!Evaluation::writeComparisonResultJson(result, options.outputJsonFilename)) {
      LogError(kLogCategory, "Failed to write JSON output to %s", options.outputJsonFilename.c_str());
      return -1;
    }
    LogInfo(kLogCategory, "Wrote comparison JSON to %s", options.outputJsonFilename.c_str());
  }

  return 0;
}
