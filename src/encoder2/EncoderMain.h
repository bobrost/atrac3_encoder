#pragma once

//#include "Atrac3Encoder.h"
#include "../util/CommandLineOptionsParser.h"
#include "EncoderOptions.h"
#include "EncodingAlgorithms.h"
#include "io/WavFile.h"
// #include "io/AudioSource.h"
#include "util/Logging.h"
#include "util/Stopwatch.h"
#include "dsp/QMF.h"
#include "dsp/DCT.h"
#include <array>

namespace Encoder2 {

  using EncoderOptions = Atrac3Encoding::EncoderOptions;

  struct MultichannelAudioBuffer {
    // same number of samples for each channel
    std::vector<FloatArray> samples;
  };

  class EncoderMain {
  public:
    bool run(int argn, char** argv);
  private:
    static bool parseCommandLineOptions(EncoderOptions& options, int argn, char** argv);

    struct EncodingAttempt {
      // The previous encoding frame that this one overlaps with
      std::shared_ptr<EncodingAttempt> prev;

      size_t maxBlockSizeBytes = Atrac3::kLP2BytesPerSoundUnitChannel;

      // 4 Subbands scaled by the encoding window (512 samples each)
      std::array<FloatArrayPtr,Atrac3::kNumSubbands> subbands;
      // The 1024-point frequency spectrum (256 points per subband)
      FloatArrayPtr spectrum;
      // The SoundUnit frame structure
      EncoderFrame frame;

      // TODO: post-encoding residual error per subband
      // TODO: encoding accuracy score

      // The encoded output bitstream data
      ByteArray outputBytes;

      // Copy and scale 512 samples from the source subbands, and scale them by
      // the encoding window
      bool initWindowedSubbands(const Atrac3::Atrac3Constants& constants, const std::array<FloatArray,Atrac3::kNumSubbands>& source);
      bool initSpectrumFromSubbands();
      // @param useBitAllocation Use perceptual bit allocation (true), or the original constant table (false)
      bool encodeSpectrumToFrame(const Atrac3::Atrac3Constants& constants,
        const EncodingAlgorithms::EncodingConstants& encodingConstants, bool useBitAllocation);
      bool encodeSoundUnitToBytes(const Atrac3::Atrac3Constants& constants);
    };

    struct EncodingChannel {
      const Atrac3::Atrac3Constants* constants = nullptr;
      const EncodingAlgorithms::EncodingConstants* encodingConstants = nullptr;
      const EncoderOptions* options = nullptr;

      // Encoded output sound units that aren't necessarily 192 bytes each
      std::vector<ByteArray> outputBlocks;
      //std::vector<float> inputSamples; // buffer, process while data available
      Qmf::QuadBandSplitter qmf;

      //std::vector<std::shared_ptr<EncodingAttempt>> attempts;

      
      // The output streams from the QMF splitter
      std::array<FloatArray,Atrac3::kNumSubbands> qmfSubbands;
      // TODO: This should be something other than vector<float>, so that it can
      // more efficiently handle the streaming queued buffer approach. It processes
      // in chunks of 512 (easiest if contiguous) and removes half-chunks of 256, so
      // designing around that would be helpful

      //void init(const Atrac3::Atrac3Constants* constants);
      void init(
        const Atrac3::Atrac3Constants* constants,
        const EncodingAlgorithms::EncodingConstants* encodingConstants,
        const EncoderOptions* options);
      // @return Num QMF output samples generated per channel
      int appendInputSamples(const float* sourceSamples, size_t numSamples);
      // @return Whether continued with no error
      bool processAvailableData();
      // @return Whether continued with no error
      bool processStreamEnd();
      // @return Whether continued with no error
      bool processSingleFrame();
    };

    // Read an entire WAV file all at once. Must be CD-quality stereo
    MultichannelAudioBuffer readPcmSamplesFromFile(const std::string& filename) const;

    // Handle incoming stereo audio data
    // @return Whether continued with no error
    bool onAudioData(const float* left, const float* right, size_t numSamples, bool isEndOfStream);


    ByteArray concatenateSoundUnits() const;
    // Decode the encoded payload in memory, compare it against the source audio, and log the
    // perceptual error (also writing JSON detail if requested by the options)
    // @return Whether the measurement succeeded
    bool measureEncodedQuality(const MultichannelAudioBuffer& source, const ByteArray& atracPayload) const;
    // Write the left and right output blocks to a WAV file (with proper zero-padding per block)
    // TODO: output to a stream
    bool writeOutputWavFile(const std::string& filename, const ByteArray& wavAudioDataPayload) const;

    EncoderOptions _options;
    EncodingChannel _leftChannel, _rightChannel;
  };

} // namespace
