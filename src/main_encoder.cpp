#include <functional>

#include "io/WavFile.h"
#include "io/Bitstream.h"
#include "atrac/AtracConstants.h"
#include "atrac/AtracRender.h"
#include "util/Logging.h"
#include "util/MathUtil.h"
#include "util/CommandLineOptionsParser.h"

namespace {
  constexpr const char* kLogCategory = "AtracEncoder";
}

class PsychoacousticModel {
public:
private:
/*
- provide the threshold of hearing per frequency for each frame of the encoding, dynamically changing over time.
- When using gain control, threshold should adjust frequency dependent. Measure the spectrum before and after applying gain control to determine the relative change in threshold per frequency.
- [ ] Allow a configurable maximum dB(A) for relative threshold of hearing, default 100 to match lameenc
- [ ] Probably use a sliding FFT window that is different from the DCT window, and has a step that is faster than the DCT window size. FT size does not need to match any given window size. It only needs to provide enough frequency resolution
- [ ] Quality of each encoded window should be configurable for either the RMSE of the generated PCM signal or the perceptual quality of the frequency spectrum
- [ ] 


*/
};

struct EncoderOptions {
  std::string inputFilename;
  std::string outputFilename;
  LogLevel logLevel = LogLevel::Info;

  // TODO: source from stdin instead of a file?
  // TODO: optional other non-WAV output format?
};

// Support class to interpret 16-bit PCM audio data
class PcmStereoAudioDataReader {
 private:
  const uint8_t* _data;
  //size_t _numBytes;
  IO::Endian _endian;
  size_t _numSamplesPerChannel;
 public:
  PcmStereoAudioDataReader(const uint8_t* data, size_t numBytes, IO::Endian endian)
    : _data(data), /*_numBytes(numBytes),*/ _endian(endian)
    , _numSamplesPerChannel(numBytes / 4) {}
  
  size_t getNumSamplesPerChannel() const { return _numSamplesPerChannel;}

  // Get data converted from signed 16-bit integer to float (still in +/- 15-bit range)
  // @param channel 0 (left) or 1 (right)
  // @param startOffset Starting point in samples for this channel
  // @param numSamples Maximum number of samples to read for this channel
  // @param result The target buffer to fill. Should be numSamples large. Will be zero-padded if past the end
  // @return Number of samples read (excludes any zero padding)
  size_t getChannelSamples(size_t channel, size_t startSample, float* result, size_t numSamples) const {
    size_t numValidSamples = (startSample >= _numSamplesPerChannel ?
      0 : std::min(numSamples, _numSamplesPerChannel - startSample));
    for (size_t i=0; i<numSamples; ++i) {
      result[i] = getSample(channel, startSample+i);
    }
    return numValidSamples;
  }

  size_t getChannelSamples(size_t channel, size_t startSample, int16_t* result, size_t numSamples) const {
    size_t numValidSamples = (startSample >= _numSamplesPerChannel ?
      0 : std::min(numSamples, _numSamplesPerChannel - startSample));
    for (size_t i=0; i<numSamples; ++i) {
      result[i] = getSample(channel, startSample+i);
    }
    return numValidSamples;
  }

  /*
  template<typename T>
  size_t getChannelSamples(size_t channel, size_t startSample, std::vector<T>& buffer) {
    return getChannelSamples(channel, startSample, buffer.data(), buffer.size());
  }
  */

  int16_t getSample(size_t channel, size_t sampleOffset) const {
    return (sampleOffset >= _numSamplesPerChannel ? 0 :
      IO::readInt16(_endian, _data, sampleOffset*4 + channel*2));
  }

};

bool isCdQualityWavFile(const WavFileInfo& wavInfo) {
  return (
    wavInfo.audioDataFormat == 1 && // uncompressed PCM
    wavInfo.bitsPerSample == 16 &&
    wavInfo.samplesPerSecond == 44100 &&
    //wavInfo.blockAlign == Atrac3::kLP2BytesPerStereoBlock &&
    //wavInfo.bytesPerSecond == Atrac3::kLP2BytesPerSecond &&
    wavInfo.numChannels == 2);
}

// Forward encoding state for one channel
struct ChannelEncoderState {

};

bool runEncoder(const EncoderOptions& options, const PcmStereoAudioDataReader& audioReader) {

  const size_t startSample = 44100 * 10;
  std::vector<int16_t> buffer(1024);
  audioReader.getChannelSamples(0, startSample, buffer.data(), buffer.size());
  for (size_t i=0; i<buffer.size(); ++i) {
    printf("%d, %s", buffer[i], (i%20==0 && i!=0?"\n":""));
  }
  printf("\n");

  // TODO: set options for the QMF quad band splitter (standard or max-error-targeting)
  // TODO: feed audio data into the quad-band QMF splitter
  //   including zero-padding the end to fill the last output buffer.
  //   as it produces enough audio per subband, pull out chunks and process them.



  /*
  // TODO: read sample data into the QMF stream for each channel

  // 2048 input samples per block (with 1024 overlap with each neighbor)
  constexpr size_t kNumSamplesPerBlock = Atrac3::kNumOutputSamplesPerSoundUnit*2;

  FloatArray leftPcm(Atrac3::kNumOutputSamplesPerSoundUnit*2);
  size_t totalNumSamples = reader.getNumSamplesPerChannel();
  size_t totalNumBlocks = (totalNumSamples < 2048 ? 1 : (totalNumSamples / 1024) - 1);
  for (size_t blockIndex = 0; blockIndex < totalNumBlocks; ++blockIndex) {

  }
  */
  // TODO: left and right channels, get progressive overlapping chunks of PCM data

  //size_t numBlocks = reader.getNumSamplesPerChannel() / 

  /*



  WavWriter wavWriter;
  if (!wavWriter.open(options.outputFilename, true, 44100)) {
    LogError(kLogCategory, "Could not open output WAV file: %s", options.outputFilename.c_str());
    return -1;
  }
  LogInfo(kLogCategory, "Start output WAV file: %s", options.outputFilename.c_str());
  LogInfo(kLogCategory, "Start decoding ATRAC3 data (%d bytes)", (int)atracData.size());

  Atrac3Frame::Parser parser;
  Atrac3Render::ChannelRenderState leftChannel, rightChannel;
  int numStereoBlocks = static_cast<int>(atracData.size()) / Atrac3::kLP2BytesPerStereoBlock;

  //numStereoBlocks = 44 * 30; // shorter clip for testing
  size_t numOutputSamplesPerChannel = 0;
  for (int blockIndex = 0; blockIndex < numStereoBlocks; ++blockIndex) {
    // Left channel
    int leftOffset = blockIndex * Atrac3::kLP2BytesPerStereoBlock;
    BitstreamReader leftBitstream(&atracData[leftOffset], Atrac3::kLP2BytesPerSoundUnitChannel);
    Atrac3Frame::SoundUnit leftSoundUnit;
    parser.parseSoundUnit(leftBitstream, leftSoundUnit);
    Atrac3Render::renderSoundUnit(leftChannel, leftSoundUnit);

    // Right channel
    int rightOffset = leftOffset + Atrac3::kLP2BytesPerSoundUnitChannel;
    BitstreamReader rightBitstream(&atracData[rightOffset], Atrac3::kLP2BytesPerSoundUnitChannel);
    Atrac3Frame::SoundUnit rightSoundUnit;
    parser.parseSoundUnit(rightBitstream, rightSoundUnit);
    Atrac3Render::renderSoundUnit(rightChannel, rightSoundUnit);

    // Append the interleaved stereo audio data to the output file
    wavWriter.appendFloat16StereoNonInterleaved(leftChannel.outputPcm, rightChannel.outputPcm);
    numOutputSamplesPerChannel += leftChannel.outputPcm.size();
    leftChannel.outputPcm.clear();
    rightChannel.outputPcm.clear();

    if (blockIndex == numStereoBlocks-1 || blockIndex % 20 == 0) {
      LogVerbose(kLogCategory, "Decoded frame %d / %d", blockIndex, numStereoBlocks);
    }
  }
  wavWriter.close();

  int durationSeconds = static_cast<int>(numOutputSamplesPerChannel / 44100);
  LogInfo(kLogCategory, "Done, audio file duration %d:%02d", durationSeconds/60, durationSeconds%60);
  return 0;
  */
  return -1;
}

int main(int argn, char** argv) {
  // Make sure the logger exists so the command line options parser can output errors initially
  PrintfLogger logger;
  logger.setLevel(LogLevel::Error);
  ILogger::Set(&logger);

  // Set up initial options
  EncoderOptions options;
  //options.inputFilename = "data/play_dead_atrac3_lp2.wav";
  options.outputFilename = "output_lp2.wav";

  // Parse options from the command line
  CommandLineOptionsParser optionsParser;
  optionsParser.add({"-i","--input"}, options.inputFilename, "Select the input filename (a .wav file in uncompressed PCM format)");
  optionsParser.add({"-o","--output"}, options.outputFilename, "Select the output filename (a .wav file in ATRAC3 LP2 format)");
  optionsParser.add({"-q","--quiet"}, [&](){options.logLevel = LogLevel::None;}, "No logging");
  optionsParser.add({"--info"}, [&](){options.logLevel = LogLevel::None;}, "Info level logging (default)");
  optionsParser.add({"-v","--verbose"}, [&](){options.logLevel = LogLevel::Verbose;}, "Verbose logging");
  optionsParser.add({"-d","--debug"}, [&](){options.logLevel = LogLevel::Debug;}, "Debug level logging (all log messages)");
  if (argn == 1 || !optionsParser.parse(argn, argv)) {
    optionsParser.printHelp();
    return -1;
  }
  logger.setLevel(options.logLevel);

  // Load WAV file, ensure the format, and read the data
  // TODO: convert sample rate if necessary (or just abort if not 44100)
  LogInfo(kLogCategory, "Reading source WAV file: %s", options.inputFilename.c_str());
  WavFileInfo wavInfo;
  std::vector<uint8_t> rawAudioData;
  if (!readWavFile(options.inputFilename, wavInfo, rawAudioData)) {
    LogError(kLogCategory, "Unable to read WAV file %s", options.inputFilename.c_str());
    return -1;
  }
  if (!isCdQualityWavFile(wavInfo)) {
    LogError(kLogCategory, "WAV file is not CD quality format: %s", options.inputFilename.c_str());
    return -1;
  }
  PcmStereoAudioDataReader audioReader(
    rawAudioData.data(), rawAudioData.size(), wavInfo.endian);

  // Run the encoder
  bool ok = runEncoder(options, audioReader);
  return (ok ? 0 : -1);
}
