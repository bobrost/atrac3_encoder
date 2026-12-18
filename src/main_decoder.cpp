#include <functional>

#include "io/WavFile.h"
#include "io/Bitstream.h"
#include "atrac/AtracConstants.h"
#include "atrac/Lp2Decoding.h"
#include "util/Logging.h"
#include "util/MathUtil.h"
#include "util/CommandLineOptionsParser.h"

namespace {
  constexpr const char* kLogCategory = "AtracDecoder";
}

struct DecoderOptions {
  std::string inputFilename;
  std::string outputFilename;
  LogLevel logLevel = LogLevel::Info;

  // TODO: source from stdin instead of a file?
  // TODO: optional other non-WAV output format?
};

bool isLP2WavFile(const WavFileInfo& wavInfo) {
  return (
    wavInfo.audioDataFormat == Atrac3::kWavFormatAtrac3 &&
    wavInfo.bitsPerSample == 0 &&
    wavInfo.blockAlign == Atrac3::kLP2BytesPerStereoBlock &&
    // The exact rate is 16537.5 bytes per second (384 bytes per 1024 samples at 44.1 kHz), which
    // encoders round either way
    (wavInfo.bytesPerSecond == Atrac3::kLP2BytesPerSecond ||
      wavInfo.bytesPerSecond == Atrac3::kLP2BytesPerSecond + 1) &&
    wavInfo.numChannels == 2);
}

int runDecoder(const DecoderOptions& options) {
  LogInfo(kLogCategory, "Decoding LP2 WAV file: %s", options.inputFilename.c_str());

  WavFileInfo wavInfo;
  std::vector<uint8_t> atracData;
  if (!readWavFile(options.inputFilename, wavInfo, atracData)) {
    LogError(kLogCategory, "Unable to read WAV file %s", options.inputFilename.c_str());
    return -1;
  }

  if (!isLP2WavFile(wavInfo)) {
    LogError(kLogCategory, "WAV file is not ATRAC3 LP2 format: %s", options.inputFilename.c_str());
    return -1;
  }

  LogInfo(kLogCategory, "Start decoding ATRAC3 data (%d bytes)", (int)atracData.size());
  std::vector<FloatArray> channels;
  if (!Atrac3Decoding::decodeLp2Stereo(atracData, channels)) {
    LogError(kLogCategory, "Unable to decode ATRAC3 data");
    return -1;
  }
  const size_t numOutputSamplesPerChannel = channels[0].size();

  WavWriter wavWriter;
  if (!wavWriter.open(options.outputFilename, true, 44100)) {
    LogError(kLogCategory, "Could not open output WAV file: %s", options.outputFilename.c_str());
    return -1;
  }
  LogInfo(kLogCategory, "Writing output WAV file: %s", options.outputFilename.c_str());
  wavWriter.appendFloat16StereoNonInterleaved(channels[0], channels[1]);
  wavWriter.close();

  int durationSeconds = static_cast<int>(numOutputSamplesPerChannel / 44100);
  LogInfo(kLogCategory, "Done, audio file duration %d:%02d", durationSeconds/60, durationSeconds%60);
  return 0;
}

int main(int argn, char** argv) {
  // Make sure the logger exists so the command line options parser can output errors initially
  PrintfLogger logger;
  logger.setLevel(LogLevel::Error);
  ILogger::Set(&logger);

  // Set up initial options
  DecoderOptions options;
  options.inputFilename = "data_local/play_dead_atrac3_lp2.wav";
  options.outputFilename = "output.wav";

  // Parse options from the command line
  CommandLineOptionsParser optionsParser;
  optionsParser.add({"-i","--input"}, options.inputFilename, "Select the filename for the input file (a .wav file in ATRAC3 LP2 format)");
  optionsParser.add({"-o","--output"}, options.outputFilename, "Select the output .wav file to write");
  optionsParser.add({"-q","--quiet"}, [&](){options.logLevel = LogLevel::None;}, "No logging");
  optionsParser.add({"--info"}, [&](){options.logLevel = LogLevel::Info;}, "Info level logging (default)");
  optionsParser.add({"-v","--verbose"}, [&](){options.logLevel = LogLevel::Verbose;}, "Verbose logging");
  optionsParser.add({"-d","--debug"}, [&](){options.logLevel = LogLevel::Debug;}, "Debug level logging (all log messages)");
  if (argn == 1 || !optionsParser.parse(argn, argv)) {
    optionsParser.printHelp();
    return -1;
  }
  logger.setLevel(options.logLevel);

  // Run the decoder
  return runDecoder(options);
}
