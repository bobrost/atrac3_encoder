#include "Atrac3Encoder.h"

#include "io/WavFile.h"
namespace Atrac3Encoder {

  constexpr const char* kLogCategory = "Encoder";

  Encoder::Encoder(const EncoderOptions& options, IAudioSource* audioSource, IDataTarget* outputTarget)
    : _options(options)
    , _audioSource(audioSource)
    , _outputTarget(outputTarget)
    , _constants(Atrac3::Atrac3Constants())
    //, _left(_constants)
    //, _right(_constants)
     {
      _left.init(_constants);
      _right.init(_constants);
     }
  

  bool Encoder::isEncodingComplete() const {
    return (_audioSource->isComplete() &&
      (_sampleReadOffset >= _audioSource->getNumSamplesPerChannel()));
  }

  
  void Encoder::processAvailableFrames() {
    while (processSingleLP2Frame()) {}
  }

  bool Encoder::processSingleLP2Frame() {
    if (isEncodingComplete()) {
      return false;
    }

    // Make sure there's enough data available
    // For LP2, process 2048 input samples at a time, but then advance 1024 samples for the
    // next, to account for 50% TDAC overlap.
    constexpr size_t kNumSamplesToAdvance = Atrac3::kNumOutputSamplesPerSoundUnit;
    constexpr size_t kNumSamplesToProcess = kNumSamplesToAdvance * 2;
    size_t numSamplesAvailable = _audioSource->getNumSamplesPerChannel();
    if (_sampleReadOffset + kNumSamplesToProcess >= numSamplesAvailable && !_audioSource->isComplete()) {
      // TODO: handle finalizing the stream if needed
      return false;
    }
    // For Feed data to each channel
    _inputBuffer.resize(kNumSamplesToProcess);
    _audioSource->getChannelSamples(0, _sampleReadOffset, _inputBuffer.data(), kNumSamplesToProcess);
    bool hasProgress = processLP2ChannelFrame(_inputBuffer, _left);
    _audioSource->getChannelSamples(1, _sampleReadOffset, _inputBuffer.data(), kNumSamplesToProcess);
    hasProgress |= processLP2ChannelFrame(_inputBuffer, _right);

    // TODO: output data for newly encoded frames (384 bytes per LP2 stereo frame)
    _outputBuffer.resize(Atrac3::kLP2BytesPerStereoBlock);
    _outputTarget->write(_outputBuffer.data(), _outputBuffer.size());

    // Advance counters
    _sampleReadOffset += kNumSamplesToAdvance;
    printf("Progress %d of %d samples\n", (int)_sampleReadOffset, (int)numSamplesAvailable);
    return hasProgress;
  }

  bool Encoder::processLP2ChannelFrame(const FloatArray& inputSamples, ChannelState& channel) {
    // TODO do the encoding
    channel.appendInput(inputSamples.data(), inputSamples.size());
    return channel.processAvailableData();
  }

  void Encoder::ChannelState::init(const Atrac3::Atrac3Constants& constants) {
    // TODO: Options for standard, asymmetric, or gradient descent QMF splitter
    _qmfSplitter.init(constants.qmfHalfCoefficients, Atrac3::kQmfEncodingScale);
  }

  void Encoder::ChannelState::appendInput(const float* samples, size_t numSamples) {
    _totalSamplesPerSubband += _qmfSplitter.processInput(
      samples, numSamples,
      _subbandStreams[0], _subbandStreams[1],
      _subbandStreams[2], _subbandStreams[3]);
  }

  bool Encoder::ChannelState::processAvailableData() {
    /*
    read 1024 new samples -> QMF split, 256 new samples per subband

    (option) incorporate previous frame output error into current frame subband input

    determine gain curves and next frame level codes (per subband):
    - prev frame's gain curve applies to 1st half (256 samples) of window
    - this gain curve applies to 2nd half of window (the new samples)
    - (option) generate multiple potential gain curves

    read 512 samples per subband, apply encoding scaling window to each
    perform mDCT on each subband, generate full 1024 spectrum

    determine tonal components
    - (option) generate multiple sets based on thresholds and harmonics
    determine spectrum and scale factors
    - (option) determine allocation based on psychoacoustics

    iterate to improve quality within bit budget
    write data chunk to bitstream
    advance input by 256 samples per subband for next frame
    (option) expire no longer needed input data for buffer recycling
    
    */

    // EncoderSupport::selectGainCompensation(_constants, )

    return true;
  }

  void Encoder::ChannelState::finalize() {
    // TODO
  }



  

  bool runEncoder(const EncoderOptions& options, const PcmStereoAudioDataReader& audioReader) {

    constexpr size_t kNumInputSamplesPerBuffer = 512;
    size_t kTotalSamplesPerChannel = audioReader.getNumSamplesPerChannel();
    size_t totalInputSamplesRead = 0;
    FloatArray inputBuffer(kNumInputSamplesPerBuffer);

    Atrac3::Atrac3Constants constants;
    Lp2ChannelEncoder left(constants);  
    Lp2ChannelEncoder right(constants);
    // TODO: set options for the QMF quad band splitter (standard or max-error-targeting)

    auto startTimestamp = std::chrono::high_resolution_clock::now();

    // Keep reading data from the audioReader until the total cumulative data outputted to
    // the subbands is at least the input size
    while (totalInputSamplesRead < kTotalSamplesPerChannel) {
      audioReader.getChannelSamples(0, totalInputSamplesRead, inputBuffer.data(), kNumInputSamplesPerBuffer);
      left.appendInput(inputBuffer); // Internally processes as many frames as the data allows

      audioReader.getChannelSamples(1, totalInputSamplesRead, inputBuffer.data(), kNumInputSamplesPerBuffer);
      right.appendInput(inputBuffer); // Internally processes as many frames as the data allows

      totalInputSamplesRead += kNumInputSamplesPerBuffer;
      //printf("read %d of %d samples\n", (int)totalInputSamplesRead, (int)kTotalSamplesPerChannel);
      printf("encoded %d frames\n", left.getNumFramesEncoded());
    }

    left.finalize(kTotalSamplesPerChannel);
    right.finalize(kTotalSamplesPerChannel);

    auto endTimestamp = std::chrono::high_resolution_clock::now();
    auto durationUs = std::chrono::duration_cast<std::chrono::microseconds>(endTimestamp - startTimestamp);
    double audioDurationSeconds = (double)kTotalSamplesPerChannel / 44100.0;
    double encodingDurationSeconds = (double)durationUs.count() / 1000000.0;
    LogInfo(kLogCategory, "Encoded %0.02f seconds audio in %0.02f seconds (%0.02fx speedup)\n",
      audioDurationSeconds, encodingDurationSeconds, audioDurationSeconds / encodingDurationSeconds);


    // TODO: WavWriter with atrac3 data
    WavFileInfo info;
    info.audioDataFormat = Atrac3::kWavFormatAtrac3;
    info.bitsPerSample = 0;
    info.blockAlign = Atrac3::kLP2BytesPerStereoBlock;
    info.bytesPerSecond = Atrac3::kLP2BytesPerSecond;
    info.numChannels = 2;
    info.samplesPerSecond = 44100;

    WavWriter writer;
    writer.open(options.outputFilename, info);
    // TODO for each block, append left and right
    // writer.appendAudioData(left.getEncodedAudioData());
    // writer.appendAudioData(right.getEncodedAudioData());
    writer.close();

    
    /*
    TODO:
    zero-pad the input until states.totalSamplesPerSubband is at least totalInputSamplesRead/4,
    then zero-pad subbands to allow a final frame encoding (256 samples per subband).
    finalize encoders, write to disk.
    */



    // 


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
    return false;
  }

} // namespace Atrac3Encoder
