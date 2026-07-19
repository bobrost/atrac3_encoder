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
  std::string outputJsonFilename; // Optional, see --output-json
  LogLevel logLevel = LogLevel::Info;
};

bool parseCommandLineOptions(EvaluationOptions& options, int argn, char** argv) {
  CommandLineOptionsParser optionsParser;
  optionsParser.add({"-l","--lossless"}, options.originalFilename, "Select the lossless target .wav file (uncompressed PCM)");
  optionsParser.add({"-e","--encoded"}, options.encodedFilename, "Select the lossy encoded .wav file to evaluate (uncompressed PCM)");
  optionsParser.add({"--fft-size"}, options.fftSizeArg, "Analysis frame size in samples (default 512)");
  optionsParser.add({"--overlap"}, options.overlapArg, "Fraction of each analysis frame that overlaps the next, e.g. 0.5 for 50% (default 0.5)");
  optionsParser.add({"--reference-spl"}, options.referenceSplDbArg, "Assumed dB SPL of a 0 dBFS full-scale signal (default 96.0)");
  optionsParser.add({"-o","--output-json"}, options.outputJsonFilename,
    "Write full per-frame spectrum/error data as JSON to this file (viewable with tools/wav_compare_viewer.html)");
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

int main(int argn, char** argv) {
  PrintfLogger logger;
  logger.setLevel(LogLevel::Info);
  ILogger::Set(&logger);

  // Set up initial options, and parse command line flags
  EvaluationOptions options;
  if (!parseCommandLineOptions(options, argn, argv)) {
    return -1;
  }
  logger.setLevel(options.logLevel);

  Evaluation::PerceptualComparisonOptions comparisonOptions;
  comparisonOptions.fftSize = std::stoi(options.fftSizeArg);
  comparisonOptions.overlapFraction = std::stof(options.overlapArg);
  comparisonOptions.referenceSplDb = std::stof(options.referenceSplDbArg);
  comparisonOptions.storePerBinSpectrums = !options.outputJsonFilename.empty();

  LogInfo(kLogCategory, "Comparing lossless '%s' against encoded '%s' (fftSize=%d, overlap=%.0f%%)",
    options.originalFilename.c_str(), options.encodedFilename.c_str(),
    comparisonOptions.fftSize, comparisonOptions.overlapFraction * 100.0f);

  Evaluation::PerceptualComparisonResult result;
  if (!Evaluation::perceptuallyCompareWavFiles(options.originalFilename, options.encodedFilename, comparisonOptions, result)) {
    LogError(kLogCategory, "Comparison failed");
    return -1;
  }

  for (const Evaluation::FramePerceptualError& frame : result.frames) {
    double timeSeconds = result.sampleRate > 0 ?
      static_cast<double>(frame.startSample) / static_cast<double>(result.sampleRate) : 0.0;
    LogInfo(kLogCategory, "Frame %d (t=%.3fs): %.2f dB perceptual error (rMSE)",
      frame.frameIndex, timeSeconds, frame.rmseDb);
  }

  LogInfo(kLogCategory, "Analyzed %d frames over %d samples. Overall perceptual error (rMSE): %.2f dB",
    (int)result.frames.size(), (int)result.numSamplesAnalyzed, result.overallRmseDb);

  if (!options.outputJsonFilename.empty()) {
    if (!Evaluation::writeComparisonResultJson(result, options.outputJsonFilename)) {
      LogError(kLogCategory, "Failed to write JSON output to %s", options.outputJsonFilename.c_str());
      return -1;
    }
    LogInfo(kLogCategory, "Wrote comparison JSON to %s", options.outputJsonFilename.c_str());
  }

  return 0;
}
