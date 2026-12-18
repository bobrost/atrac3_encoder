#include <functional>

#include "io/WavFile.h"
#include "io/Bitstream.h"
#include "atrac/AtracConstants.h"
#include "atrac/AtracRender.h"
#include "dsp/QMF.h"
#include "util/Logging.h"
#include "util/MathUtil.h"
#include "util/CommandLineOptionsParser.h"
#include "util/Stopwatch.h"
//#include "io/PcmStereoAudioDataReader.h"

//#include "encoder/Atrac3Encoder.h"
//#include "encoder2/Atrac3Encoder.h"

#include "encoder2/EncoderMain.h"

#if 0
namespace {
  constexpr const char* kLogCategory = "AtracEncoder";
}

bool parseCommandLineOptions(Atrac3Encoder_v1::EncoderOptions& options, int argn, char** argv) {
  CommandLineOptionsParser optionsParser;
  optionsParser.add({"-i","--input"}, options.inputFilename, "Select the input filename (a .wav file in uncompressed PCM format)");
  optionsParser.add({"-o","--output"}, options.outputFilename, "Select the output filename (a .wav file in ATRAC3 LP2 format)");
  optionsParser.add({"-q","--quiet"}, [&](){options.logLevel = LogLevel::None;}, "No logging");
  optionsParser.add({"--info"}, [&](){options.logLevel = LogLevel::None;}, "Info level logging (default)");
  optionsParser.add({"-v","--verbose"}, [&](){options.logLevel = LogLevel::Verbose;}, "Verbose logging");
  optionsParser.add({"-d","--debug"}, [&](){options.logLevel = LogLevel::Debug;}, "Debug level logging (all log messages)");
  optionsParser.add({"--skip-encoding"}, [&](){options.skipEncoding = true;}, "Load the input file, but do not do any encoding");
  if (argn == 1 || !optionsParser.parse(argn, argv)) {
    optionsParser.printHelp();
    return false;
  }
  return true;
}

int main1(int argn, char** argv) {
  // Make sure the logger exists so the command line options parser can output errors initially
  PrintfLogger logger;
  logger.setLevel(LogLevel::Error);
  ILogger::Set(&logger);

  // Set up initial options, and parse command line flags
  Atrac3Encoder_v1::EncoderOptions options;
  //options.inputFilename = "data_local/play_dead_atrac3_lp2.wav";
  options.inputFilename = "data_local/bjork_play_dead_pcm.wav";
  options.outputFilename = "output_lp2.wav";
  if (!parseCommandLineOptions(options, argn, argv)) {
    return -1;
  }
  logger.setLevel(options.logLevel);

  // Read and verify the input WAV file
  // Load WAV file, ensure the format, and read the data
  LogInfo(kLogCategory, "Reading source WAV file: %s", options.inputFilename.c_str());
  WavFileInfo wavInfo;
  std::vector<uint8_t> rawAudioData;
  if (!readWavFile(options.inputFilename, wavInfo, rawAudioData)) {
    LogError(kLogCategory, "Unable to read WAV file %s", options.inputFilename.c_str());
    return -1;
  }
  if (!isCdQualityWavFile(wavInfo)) {
    LogError(kLogCategory, "WAV file is not CD quality format (44.1 kHz stereo PCM): %s", options.inputFilename.c_str());
    return -1;
  }

  // TODO: The audio data reader should handle format conversion if not 44.1 kHz stereo
  PcmStereoAudioDataReader audioReader(
    rawAudioData.data(), rawAudioData.size(), wavInfo.endian);

  if (options.skipEncoding) {
    LogInfo(kLogCategory, "Skipping encoding");
    return 0;
  }

  NullDataTarget outputTarget;
  Atrac3Encoder_v1::Encoder encoder(options, &audioReader, &outputTarget);
  Stopwatch stopwatch;
  while (!encoder.isEncodingComplete()) {
    encoder.processAvailableFrames();
  }
  double encodingDuration = stopwatch.getElapsedSeconds();
  double audioDuration = (double)audioReader.getNumSamplesPerChannel() / 44100.0;
  LogInfo(kLogCategory, "Encoded %0.02f seconds audio in %0.02f seconds (%0.02fx speedup)",
    audioDuration, encodingDuration, audioDuration / encodingDuration);
  LogInfo(kLogCategory, "Wrote %d bytes", (int)outputTarget.getNumBytesWritten());


  // Run the encoder
  //bool ok = runEncoder(options, audioReader);
  //return (ok ? 0 : -1);
  return 0;
}
#endif


/*
Change to buffer push approach? Better for stdin, streamed input, or various encoders

struct ByteBuffer {const uint8_t* bytes; size_t numBytes};
struct AudioBuffer {const float* samples; int numChannels; int numSamplesPerChannel;};



class IBytesTarget {
public:
  virtual ~IBytesTarget() = default;
  virtual void onBytesAvailable(const uint8_t* buffer, size_t numBytes) = 0;
  virtual void onBytesEnd() = 0;
};
class IAudioTarget {
public:
  virtual ~IAudioTarget() = default;
  virtual void onSamplesAvailable(const float* samples, int numChannels, int numSamplesPerChannel) = 0;
  virtual void onSamplesEnd() = 0;
};

[file reader, stdin]
-> IBytesTarget (wav decoder, mp3 decoder, flac decoder)
-> IAudioTarget (convert sample rate and mono to stereo)
-> IAudioTarget atrac encoder
-> IBytesTarget (file writer)


class IDataTarget {
public:
  virtual ~IDataTarget() = default;
  virtual size_t getNumBytesWritten() const = 0;
  virtual void write(const uint8_t* data, size_t numBytes) = 0;
};

class 


FileReader fileReader(filename, );
WavAudioParser wavParser;
AudioSampleRateConverter sampleRateConverter;
Atrac3Encoder atracEncoder;


wavParser.onAudioSamplesAvailable(
  [](const float* interleavedSamples, int numChannels, int numSamplesPerChannel){
  atracEncoder
  });

fileReader.onDataAvailable([](const uint8_t* buffer, size_t numBytes){
  wavFileReader.appendData();
});


fileReader.readFile(bufferSize)


*/

  /*
  Encoding spectral BFUs:
  for whole array:
  - select codingMode (CLC or VLC, applies to all BFUs)
  for each bfu:
  - get the value range
  - getAbsMax(spectrum, startFrequency, numFrequencies)
  - selectScaleFactorIndex(constants, absMax)
  - select a quantization table
  - calculateMantissas(codingMode)
  at end:
  - rMSE = getRootMeanSquared(residualSpectrum, 0, 1024)
    (or could get rMSE only for the amount above threshold of hearing per frequency)

  Improvement:
  for each BFU:
  - calculate initial dB error (rMSE relative to hearing threshold) for the zero encoding block
  - determine scale factor to use for the block
  - calculate mantissas for all 7 tables (or all CLC num bits) (or just start with tables 1 and 2)
  - calculate new residual error dB and total num bits for each BFU+table
  then:
  - start each block at table selector 1
  - iteratively increase block quantization table, choosing the most efficient dB-per-bit improvement,
    as long as both bit budget and improvements are available
  - final pass, see whether any blocks can be improved by downgrading another to increase total quality
    
  */

int main(int argn, char** argv) {
  PrintfLogger logger;
  logger.setLevel(LogLevel::Info);
  ILogger::Set(&logger);

  //return main1(argn, argv);
  Encoder2::EncoderMain e;
  return e.run(argn, argv) ? 0 : 1;
}
