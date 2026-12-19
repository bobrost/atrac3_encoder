#include "EncoderMain.h"
#include "../util/CommandLineOptionsParser.h"
#include "EncoderOptions.h"
#include "EncodingAlgorithms.h"
#include "io/WavFile.h"
#include "io/AudioSource.h" // for PcmStereoAudioDataReader
#include "util/Logging.h"
#include "util/Stopwatch.h"
#include "dsp/QMF.h"
#include "dsp/DCT.h"

#include "atrac/AtracFrame.h"
#include "atrac/AtracRender.h"
#include "atrac/Lp2Decoding.h"
#include "evaluation/Evaluation.h"
#include <stdexcept>
#include <string>

namespace Encoder {

  constexpr const char* kLogCategory = "Encoder";
  constexpr int kSampleRate = 44100;
  // Input samples are in signed 16-bit units
  constexpr float kFullScaleSampleAmplitude = 32768.0f;
  // Each frame starts this many input samples after the previous one, and spans twice as many
  constexpr int64_t kFrameStepSamples = Atrac3::kNumOutputSamplesPerSoundUnit;

  bool EncoderMain::parseCommandLineOptions(EncoderOptions& options, int argn, char** argv) {
    std::string fullScaleDbSpl, modelName, measurementModelName;
    std::string levelErrorWeight, tableChangePenalty, postMaskingDecay, allocationName, floorBits;
    std::string preserveEnergyFrom;
    CommandLineOptionsParser optionsParser;
    optionsParser.add({"-i","--input"}, options.inputFilename, "Select the input filename (a .wav file in uncompressed PCM format)");
    optionsParser.add({"-o","--output"}, options.outputFilename,
      "Select the output filename (a .wav file in ATRAC3 LP2 format). Defaults to output_lp2.wav, "
      "or to no output file when measuring");
    optionsParser.add({"-m","--measure"}, [&](){options.measure = true;},
      "Decode the encoded result in memory and report its perceptual error against the input");
    optionsParser.add({"--measure-json"}, options.measureJsonFilename,
      "Measure (as --measure), and write full per-frame measurement data as JSON to this file "
      "(viewable with tools/wav_compare_viewer.html)");
    optionsParser.add({"--constant-bits"}, [&](){options.useBitAllocation = false;},
      "Use the same quantization table for every spectral block, instead of perceptual bit allocation");
    optionsParser.add({"--model"}, modelName,
      "Perceptual thresholds for bit allocation: 'masking' (default; the absolute threshold of "
      "hearing plus masking by the signal) or 'ath' (the absolute threshold of hearing only)");
    optionsParser.add({"--measure-model"}, measurementModelName,
      "Perceptual thresholds for measuring the result: 'masking' (default), 'peaq' or 'ath'");
    optionsParser.add({"--allocation"}, allocationName,
      "Bit allocation rule: 'nmr' (default; a floor for every audible block, then refine the block with "
      "the worst noise-to-mask ratio) or 'sum' (minimize the summed perceptual error)");
    optionsParser.add({"--floor-bits"}, floorBits,
      "With the 'nmr' allocation: the floor precision for every audible block, in bits per value (default 2; 0 for none)");
    optionsParser.add({"--preserve-energy-from"}, preserveEnergyFrom,
      "Round each block's values to preserve its energy, from this block (0-31) up (default 0, every block; -1 for plain rounding)");
    optionsParser.add({"--no-scale-factor-search"}, [&](){options.bitAllocation.searchScaleFactors = false;},
      "Use the smallest scale factor that holds each block's peak, instead of trying larger ones while they measure better");
    optionsParser.add({"--level-error-weight"}, levelErrorWeight,
      "Bit allocation weight for keeping each block's decoded level close to the source's (default 1; 0 disables)");
    optionsParser.add({"--table-change-penalty"}, tableChangePenalty,
      "Bit allocation cost, per value, for changing a block's table from the previous frame (default 0, off)");
    optionsParser.add({"--post-masking-decay"}, postMaskingDecay,
      "How fast the masking threshold falls after a sound, in dB per millisecond (default 0.3; 0 disables post-masking)");
    optionsParser.add({"--level-dependent-spreading"},
      [&](){options.maskingModel.useLevelDependentSpreading = true;},
      "Masking model: louder sounds mask further up in frequency (Terhardt's level-dependent slope)");
    optionsParser.add({"--full-scale-db-spl"}, fullScaleDbSpl,
      "Assumed playback loudness, in dB SPL, of a full-scale sine wave (default 96)");
    optionsParser.add({"-q","--quiet"}, [&](){options.logLevel = LogLevel::None;}, "No logging");
    optionsParser.add({"--info"}, [&](){options.logLevel = LogLevel::Info;}, "Info level logging (default)");
    optionsParser.add({"-v","--verbose"}, [&](){options.logLevel = LogLevel::Verbose;}, "Verbose logging");
    optionsParser.add({"-d","--debug"}, [&](){options.logLevel = LogLevel::Debug;}, "Debug level logging (all log messages)");
    optionsParser.add({"--skip-encoding"}, [&](){options.skipEncoding = true;}, "Load the input file, but do not do any encoding");
    //if (argn == 1 || !optionsParser.parse(argn, argv)) {
    if (!optionsParser.parse(argn, argv)) {
      optionsParser.printHelp();
      return false;
    }
    if (allocationName == "sum") {
      options.bitAllocation.rule = EncodingAlgorithms::AllocationRule::SumOfSquares;
    } else if (allocationName == "nmr") {
      options.bitAllocation.rule = EncodingAlgorithms::AllocationRule::WorstNoiseToMask;
    } else if (!allocationName.empty()) {
      LogError(kLogCategory, "Unknown --allocation rule: %s (use 'sum' or 'nmr')", allocationName.c_str());
      return false;
    }
    if (!floorBits.empty()) {
      try {
        options.bitAllocation.floorBitsPerValue = std::stoi(floorBits);
      } catch (const std::exception&) {
        LogError(kLogCategory, "Invalid --floor-bits value: %s", floorBits.c_str());
        return false;
      }
    }
    if (!preserveEnergyFrom.empty()) {
      try {
        options.bitAllocation.preserveEnergyFromBlock = std::stoi(preserveEnergyFrom);
      } catch (const std::exception&) {
        LogError(kLogCategory, "Invalid --preserve-energy-from value: %s", preserveEnergyFrom.c_str());
        return false;
      }
    }
    // Parse each numeric option that was given
    const std::pair<const char*, std::pair<std::string*, float*>> numericOptions[] = {
      {"--full-scale-db-spl", {&fullScaleDbSpl, &options.fullScaleDbSpl}},
      {"--level-error-weight", {&levelErrorWeight, &options.bitAllocation.levelErrorWeight}},
      {"--table-change-penalty", {&tableChangePenalty, &options.bitAllocation.tableChangePenalty}},
      {"--post-masking-decay", {&postMaskingDecay, &options.maskingModel.postMaskingDecayDbPerMs}},
    };
    for (const auto& numericOption : numericOptions) {
      const std::string& text = *numericOption.second.first;
      if (text.empty()) {
        continue;
      }
      try {
        *numericOption.second.second = std::stof(text);
      } catch (const std::exception&) {
        LogError(kLogCategory, "Invalid %s value: %s", numericOption.first, text.c_str());
        return false;
      }
    }
    if (!modelName.empty() && !Psychoacoustics::parseModelTypeName(modelName, options.psychoacousticModel)) {
      LogError(kLogCategory, "Unknown --model: %s (expected 'masking', 'peaq' or 'ath')", modelName.c_str());
      return false;
    }
    if (!measurementModelName.empty() &&
        !Psychoacoustics::parseModelTypeName(measurementModelName, options.measurementModel)) {
      LogError(kLogCategory, "Unknown --measure-model: %s (expected 'masking', 'peaq' or 'ath')", measurementModelName.c_str());
      return false;
    }
    return true;
  }


  Psychoacoustics::LoudnessCalibration EncoderMain::getLoudnessCalibration() const {
    Psychoacoustics::LoudnessCalibration calibration;
    calibration.fullScaleDbSpl = _options.fullScaleDbSpl;
    calibration.fullScaleAmplitude = kFullScaleSampleAmplitude;
    return calibration;
  }

  bool EncoderMain::run(int argn, char** argv) {
    _options.inputFilename = "data_local/bjork_play_dead_pcm.wav";
    // Get the configuration
    if (!parseCommandLineOptions(_options, argn, argv)) {
      return false;
    }
    if (ILogger* logger = ILogger::Get()) {
      logger->setLevel(_options.logLevel);
    }
    if (!_options.measureJsonFilename.empty()) {
      _options.measure = true;
    }
    // Only write an output file when measuring if one was explicitly requested
    if (_options.outputFilename.empty() && !_options.measure) {
      _options.outputFilename = "output_lp2.wav";
    }

    Atrac3::Atrac3Constants constants;
    EncodingAlgorithms::EncodingConstants encodingConstants(constants);

    // The encoder's spectrum is calibrated like its input samples: a sine of amplitude A (in
    // signed 16-bit units) produces a spectrum peak of about A, so one calibration converts both
    _arrayPool = ArrayPool::create();
    _psychoacousticModel = Psychoacoustics::createPsychoacousticModel(
      _options.psychoacousticModel, _arrayPool, getLoudnessCalibration(), kSampleRate,
      Psychoacoustics::FrequencyGrid::atrac3Spectrum(kSampleRate), &_options.maskingModel);
    _leftChannel.init(&constants, &encodingConstants, &_options, _psychoacousticModel.get(), 0);
    _rightChannel.init(&constants, &encodingConstants, &_options, _psychoacousticModel.get(), 1);
    if (!_options.useBitAllocation) {
      LogInfo(kLogCategory, "Spectral bit allocation: constant table");
    } else {
      LogInfo(kLogCategory, "Spectral bit allocation: perceptual, against the %s model (full scale = %0.1f dB SPL)",
        _psychoacousticModel->getName(), _options.fullScaleDbSpl);
    }
    // TODO: handle streaming, stdin, FLAC, javascript hooks, sample rate conversion, mono/stereo, etc.

    // Get the input audio data (TODO: don't read the whole file at once)
    MultichannelAudioBuffer pcm = readPcmSamplesFromFile(_options.inputFilename);
    if (pcm.samples.empty()) {
      LogError(kLogCategory, "Unable to read input audio data");
      return false;
    }

    if (_options.skipEncoding) {
      LogInfo(kLogCategory, "Skipping encoding");
      return true;
    }

    // TODO:
    // In order to properly stream a WAV file while processing (as an improvement), we probably need
    // to know the size of the ATRAC3 audio data in order to write a correct WAV header and data chunk.
    // This size can be calculated deterministically from the number of samples per channel, since
    // ATRAC3 uses constant bitrate.

    // Feed the data to the encoder
    Stopwatch stopwatch;
    size_t numSamplesPerChannel = pcm.samples[0].size();
    constexpr size_t readChunkSize = 1024;
    for (size_t chunkStart = 0; chunkStart < numSamplesPerChannel; chunkStart += readChunkSize) {
      size_t chunkEnd = std::min(chunkStart + readChunkSize, numSamplesPerChannel);
      size_t chunkSize = chunkEnd - chunkStart;
      bool isEndOfStream = (chunkEnd >= numSamplesPerChannel);
      const float* left = &pcm.samples[0].data()[chunkStart];
      const float* right = &pcm.samples[1].data()[chunkStart];
      if (!onAudioData(left, right, chunkSize, isEndOfStream)) {
        LogError(kLogCategory, "Error processing audio data");
        return false;
      }
      //TODO: output data should go to streams
    }

    double encodingDuration = stopwatch.getElapsedSeconds();
    double audioDuration = static_cast<double>(numSamplesPerChannel) / 44100.0;
    LogInfo(kLogCategory, "Encoded %0.02f seconds audio in %0.02f seconds (%0.02fx speedup)",
      audioDuration, encodingDuration, audioDuration / encodingDuration);
    
    const ByteArray atracPayload = concatenateSoundUnits();
    if (!_options.outputFilename.empty()) {
      if (!writeOutputWavFile(_options.outputFilename, atracPayload)) {
        LogError(kLogCategory, "Unable to write output WAV file: %s", _options.outputFilename.c_str());
        return false;
      }
      LogInfo(kLogCategory, "Wrote output WAV file: %s", _options.outputFilename.c_str());
    }

    if (_options.measure && !measureEncodedQuality(pcm, atracPayload)) {
      return false;
    }
    return true;
  }

  bool EncoderMain::measureEncodedQuality(const MultichannelAudioBuffer& source, const ByteArray& atracPayload) const {
    // Decode exactly as the decoder tool would, including rounding to 16-bit WAV sample values,
    // so the score matches what decoding the output file and running the compare tool reports
    std::vector<FloatArray> decoded;
    if (!Atrac3Decoding::decodeLp2Stereo(atracPayload, decoded)) {
      LogError(kLogCategory, "Unable to decode the encoded audio for measurement");
      return false;
    }
    for (FloatArray& channel : decoded) {
      Atrac3Decoding::quantizeToInt16Range(channel);
    }

    Evaluation::PerceptualComparisonOptions comparisonOptions;
    comparisonOptions.storePerBinSpectrums = !_options.measureJsonFilename.empty();
    auto model = Evaluation::createComparisonModel(
      _options.measurementModel, getLoudnessCalibration(), kSampleRate, comparisonOptions, &_options.maskingModel);
    Evaluation::PerceptualComparisonResult result;
    Stopwatch stopwatch;
    if (!Evaluation::perceptuallyCompareAudio(source.samples, decoded, kSampleRate, comparisonOptions, *model, result)) {
      LogError(kLogCategory, "Unable to measure the encoded audio");
      return false;
    }
    LogVerbose(kLogCategory, "Measured in %0.02f seconds", stopwatch.getElapsedSeconds());
    Evaluation::logComparisonSummary(result, kLogCategory);

    if (!_options.measureJsonFilename.empty()) {
      if (!Evaluation::writeComparisonResultJson(result, _options.measureJsonFilename)) {
        LogError(kLogCategory, "Unable to write measurement JSON: %s", _options.measureJsonFilename.c_str());
        return false;
      }
      LogInfo(kLogCategory, "Wrote measurement JSON: %s", _options.measureJsonFilename.c_str());
    }
    return true;
  }

  bool EncoderMain::onAudioData(const float* left, const float* right, size_t chunkSize, bool isEndOfStream) {

    // TODO: this is a good place for sample rate and mono/stereo/midside conversion (LP4)

    // Analyze the incoming audio for perceptual thresholds
    _psychoacousticModel->processStereoInput(left, right, chunkSize);
    if (isEndOfStream) {
      _psychoacousticModel->processStreamEnd();
    }

    // Append incoming audio to the QMF streams for each channel
    _leftChannel.appendInputSamples(left,  chunkSize);
    _rightChannel.appendInputSamples(right, chunkSize);

    size_t prevNumFrames = _leftChannel.outputBlocks.size();
    // Process all currently available data
    if (!_leftChannel.processAvailableData() || !_rightChannel.processAvailableData()) {
      LogError(kLogCategory, "Unable to process available data");
      return false;
    }
    if (isEndOfStream) {
      if (!_leftChannel.processStreamEnd() || !_rightChannel.processStreamEnd()) {
        LogError(kLogCategory, "Unable to cleanly end stream");
        return false;
      }
    }
    size_t numFrames = _leftChannel.outputBlocks.size();
    LogVerbose(kLogCategory, "%d output frames", (int)numFrames);
    if (prevNumFrames != numFrames) {
    }
    return true;
  }

  void EncoderMain::EncodingChannel::init(
      const Atrac3::Atrac3Constants* c,
      const EncodingAlgorithms::EncodingConstants* ec,
      const EncoderOptions* o,
      Psychoacoustics::IPsychoacousticModel* model,
      int index) {
    constants = c;
    encodingConstants = ec;
    options = o;
    psychoacousticModel = model;
    channelIndex = index;
    frameIndex = 0;
    previousTables.fill(0);
    const FloatArray& athDbSpl = model->getAbsoluteThresholdsDbSpl();
    absoluteThresholds.resize(athDbSpl.size());
    model->getCalibration().dbSplToAmplitudes(athDbSpl.data(), absoluteThresholds.data(),
      static_cast<int>(athDbSpl.size()));
    qmf.init(constants->qmfHalfCoefficients, Atrac3::kQmfEncodingScale);
  }

  int EncoderMain::EncodingChannel::appendInputSamples(const float* sourceSamples, size_t numSamples) {
    // TODO: if option enabled, use gradient descent for better QMF recombination accuracy
    return qmf.processInput(
      sourceSamples, numSamples,
      qmfSubbands[0], qmfSubbands[1],
      qmfSubbands[2], qmfSubbands[3]);
  }

  bool EncoderMain::EncodingChannel::isModelReadyForNextFrame() const {
    return psychoacousticModel->isReadyThrough(frameIndex * kFrameStepSamples + 2 * kFrameStepSamples);
  }

  bool EncoderMain::EncodingChannel::processAvailableData() {
    // As long as the subbands have at least 512 samples each (and the frame's masking
    // thresholds are ready), process a frame, then remove the 256 sample overlap step for the next frame
    while (qmfSubbands[0].size() >= Atrac3::kNumSamplesPerSubband && isModelReadyForNextFrame()) {
      // Process one frame, since there's enough data available
      if (!processSingleFrame()) {
        LogError(kLogCategory, "Error processing frame");
        return false;
      }
      // Prepare for next frame by trimming the overlap portion
      for (FloatArray& sb : qmfSubbands) {
        trimStart(sb, 256); // TODO: use a more efficient data structure for this
      }
    }

    // No more data available to process
    return true;
  }

  bool EncoderMain::EncodingChannel::processStreamEnd() {
    processAvailableData();
    // TODO: Optionally check whether all residual qmf subband data is zero (silence)

    // zero-pad QMF subbands so at least 512 samples are available
    FloatArray zeros(512, 0.0f);
    for (FloatArray& sb : qmfSubbands) {
      append(zeros.data(), sb, zeros.size());
    }

    // Process one last frame
    processSingleFrame();
    return true;
  }

  bool EncoderMain::EncodingChannel::processSingleFrame() {
    // Note: Each input QMF subband stream has at least 512 samples available
    static_assert(Atrac3::kNumSamplesPerSubband == 512);
    static_assert(Atrac3::kNumSubbands == 4);
    static_assert(Atrac3::kNumFrequenciesInSpectrum == 1024);

    // Start the baseline encoding attempt
    EncodingAttempt attempt;
    if (!attempt.initWindowedSubbands(*constants, qmfSubbands)) {
      LogError(kLogCategory, "Unable to initialize windowed subbands");
      return false;
    }
    // TODO: if option enabled, add residual encoding error from previous frame
    // subbands, with proper non-unity window compensation

    if (!attempt.initSpectrumFromSubbands()) {
      LogError(kLogCategory, "Unable to init spectrum from subbands");
      return false;
    }

    /*
    Note: Encoding attempts could be a queue, or a single branching semi-recursive function:
      for each gain curve result:
      for each tonal groups result:
      for each spectral blocks result:
        calculate the encoding score and save if it's the best  
    */
    if (!attempt.frame.initEmptyFrame(1)) {
      LogError(kLogCategory, "Unable to initialize the encoding frame");
      return false;
    }
    // TODO: (if option enabled) calculate gain compensation curves, multiple attempts, then update each attempt
    // TODO: (if option enabled) calculate tonal groups, multiple attempts, then update each attempt
    // Get the perceptual thresholds for this frame's span of input, in spectrum units
    const int64_t frameStartSample = frameIndex * kFrameStepSamples;
    FloatArrayPtr thresholds = psychoacousticModel->getThresholdsDbSpl(
      channelIndex, frameStartSample, frameStartSample + 2 * kFrameStepSamples);
    psychoacousticModel->getCalibration().dbSplToAmplitudes(
      thresholds->data(), thresholds->data(), static_cast<int>(thresholds->size()));

    // Encode the spectrum
    if (!attempt.encodeSpectrumToFrame(*constants, *encodingConstants, *thresholds, absoluteThresholds, *options,
        frameIndex > 0 ? previousTables.data() : nullptr)) {
      LogError(kLogCategory, "Unable to encode spectrum");
      return false;
    }
    // Create the block data
    if (!attempt.encodeSoundUnitToBytes(*constants)) {
      LogError(kLogCategory, "Unable to convert the sound unit to bytes");
      return false;
    }

    //if (!verifyValidSoundUnit(attempt.outputBytes)) return false;
    // TODO: calculate the encoding accuracy score
    outputBlocks.push_back(attempt.outputBytes);

    // Remember this frame's tables, so the next frame can keep them where it costs little
    // (the frame's blocks are always the first N blocks, in order)
    previousTables.fill(0);
    const auto& blocks = attempt.frame.spectralBlocks.blocks;
    for (size_t b = 0; b < blocks.size() && b < previousTables.size(); ++b) {
      previousTables[b] = blocks[b].tableSelector;
    }

    // The next frame starts one step later, so earlier hops are no longer needed
    frameIndex++;
    psychoacousticModel->discardBefore(channelIndex, frameIndex * kFrameStepSamples);
    return true;
  }




  MultichannelAudioBuffer EncoderMain::readPcmSamplesFromFile(const std::string& filename) const {
    // TODO: eventually replace this with data streaming, rather than read all at once
    MultichannelAudioBuffer result;

    // Read and verify the input WAV file
    // Load WAV file, ensure the format, and read the data
    LogInfo(kLogCategory, "Reading source WAV file: %s", filename.c_str());
    WavFileInfo wavInfo;
    std::vector<uint8_t> rawAudioData;
    if (!readWavFile(filename, wavInfo, rawAudioData)) {
      LogError(kLogCategory, "Unable to read WAV file %s", filename.c_str());
      return result;
    }
    if (!isCdQualityWavFile(wavInfo)) {
      LogError(kLogCategory, "WAV file is not CD quality format (44.1 kHz stereo uncompressed PCM): %s", filename.c_str());
      return result;
    }

    // TODO: The audio data reader should handle format conversion if not 44.1 kHz stereo
    PcmStereoAudioDataReader audioReader(rawAudioData.data(), rawAudioData.size(), wavInfo.endian);
    size_t numSamples = audioReader.getNumSamplesPerChannel();
    size_t numChannels = 2;

    result.samples.resize(numChannels);
    for (size_t ch=0; ch<numChannels; ++ch) {
      std::vector<float>& samples = result.samples[ch];
      samples.resize(numSamples);
      audioReader.getChannelSamples(ch, 0, samples.data(), numSamples);
    }
    return result;
  }


  ByteArray EncoderMain::concatenateSoundUnits() const {
    // Build the full audio data for the WAV data chunk
    // For LP2, we zero-pad to encode 192 bytes per interleaved channel sound unit
    const std::vector<ByteArray>& left = _leftChannel.outputBlocks;
    const std::vector<ByteArray>& right = _rightChannel.outputBlocks;
    size_t numBlocksPerChannel = std::min(left.size(), right.size());
    size_t totalAtracBytes = numBlocksPerChannel * Atrac3::kLP2BytesPerStereoBlock;
    constexpr size_t blockSize = Atrac3::kLP2BytesPerSoundUnitChannel;
    ByteArray wavDataChunk(totalAtracBytes);
    for (size_t i=0; i<numBlocksPerChannel; ++i) {
      copyAndZeroPad(left[i], &wavDataChunk[(i*2)*blockSize], blockSize);
      copyAndZeroPad(right[i], &wavDataChunk[(i*2+1)*blockSize], blockSize);
    }
    return wavDataChunk;
  }

  bool EncoderMain::writeOutputWavFile(const std::string& filename, const ByteArray& audioDataPayload) const {
    WavFileInfo wavInfo = {
      .audioDataFormat = Atrac3::kWavFormatAtrac3,
      .bitsPerSample = 0,
      .blockAlign = Atrac3::kLP2BytesPerStereoBlock,
      .bytesPerSecond = Atrac3::kLP2BytesPerSecond,
      .endian = IO::Endian::Little,
      .numChannels = 2,
      .samplesPerSecond = 44100, // TODO: should this be 0?
    };

    // When encoded in a WAV file, ATRAC3 uses the FMT chunk extra data
    // to give details about how to interpret the stream. For MDLP audio, the
    // extra data should be 14 bytes with this format (always Little Endian):
    // - 2 bytes, unknown = 1
    // - 4 bytes, bytes per channel (192 for LP2)
    // - 2 bytes, channel mode (0 = Independent, 1 = Joint Stereo)
    // - 2 bytes, channel mode (duplicate value)
    // - 2 bytes, frame factor (always 1)
    // - 2 bytes, unknown (always 0)
    uint16_t channelMode = 0; // 0=independent, 1=joint stereo
    uint32_t bytesPerChannel = 192;
    wavInfo.extraData.resize(14);
    uint8_t* writeCursor = wavInfo.extraData.data();
    writeCursor = IO::writeUInt16LE(writeCursor, 1);
    writeCursor = IO::writeUInt32LE(writeCursor, bytesPerChannel);
    writeCursor = IO::writeUInt16LE(writeCursor, channelMode);
    writeCursor = IO::writeUInt16LE(writeCursor, channelMode); // duplicate value
    writeCursor = IO::writeUInt16LE(writeCursor, 1);
    writeCursor = IO::writeUInt16LE(writeCursor, 0);

    return writeWavFileWithDataChunk(filename, wavInfo, audioDataPayload);
  }

  bool EncoderMain::EncodingAttempt::initWindowedSubbands(
      const Atrac3::Atrac3Constants& constants,
      const std::array<FloatArray,Atrac3::kNumSubbands>& source) {
    const FloatArray& scalingWindow = constants.encodingScalingWindow;
    for (size_t i=0; i<Atrac3::kNumSubbands; ++i) {
      if (source[i].size() < Atrac3::kNumSamplesPerSubband) {
        return false;
      }
      FloatArrayPtr s = ArrayPool::getFloats(Atrac3::kNumSamplesPerSubband);
      subbands[i] = s;
      copyArrayValues(source[i].data(), s->data(), Atrac3::kNumSamplesPerSubband);
      scaleArrayInPlace(*s, scalingWindow);
    }
    return true;
  }

  bool EncoderMain::EncodingAttempt::initSpectrumFromSubbands() {
    // Allocate 1024 frequencies for the full spectrum
    spectrum = ArrayPool::getFloats(Atrac3::kNumFrequenciesInSpectrum);

    // Perform the DCT on each subband, generating 256 frequencies from each 512 sample input.
    for (size_t i=0; i<Atrac3::kNumSubbands; ++i) {
      const float* inputSignal = subbands[i]->data();
      float* outputFrequencies = &(*spectrum)[i * Atrac3::kNumFrequenciesPerSubband];
      DCT::MDCT_Fast(inputSignal, Atrac3::kNumSamplesPerSubband, outputFrequencies);
      scaleArrayInPlace(outputFrequencies, Atrac3::kNumFrequenciesPerSubband, Atrac3::kMdctEncodingScale);

      // For odd-numbered subbands, reverse the DCT output to compensate for the frequency reflection
      // that occurs during QMF upper band downsampling (Nyquist sampling theorem)
      if (i % 2 != 0) {
        reverseArrayInPlace(outputFrequencies, Atrac3::kNumFrequenciesPerSubband);
      }
    }
    return true;
  }

  bool EncoderMain::EncodingAttempt::encodeSpectrumToFrame(
      const Atrac3::Atrac3Constants& constants,
      const EncodingAlgorithms::EncodingConstants& ec,
      const FloatArray& thresholds,
      const FloatArray& absoluteThresholds,
      const EncoderOptions& options,
      const int* previousTables) {
    const bool useBitAllocation = options.useBitAllocation;

    const int frameMaxSizeBits = maxBlockSizeBytes * 8;
    const float* spectrumData = spectrum->data();

    if (useBitAllocation) {
      // Measure everything except the spectral blocks array, using a minimal 1-block array
      // (6 header bits plus a 3-bit table selector), then give the rest to the allocator
      EncoderFrame::SpectralBlocksArray& sba = frame.spectralBlocks;
      sba.blocks.assign(1, EncoderFrame::SpectralBlock());
      constants.getSpectralSubbandOffsets(0, sba.blocks[0].bfuStartFrequency, sba.blocks[0].bfuNumFrequencies);
      const int minimalFrameBits = frame.calculateFrameSizeBits(constants);
      if (minimalFrameBits < 0) {
        return false;
      }
      constexpr int kMinimalSpectralArrayBits = 6 + 3;
      const int availableBits = frameMaxSizeBits - (minimalFrameBits - kMinimalSpectralArrayBits);
      return EncodingAlgorithms::allocateSpectralBits(constants, ec, spectrumData, thresholds, absoluteThresholds, availableBits,
        options.bitAllocation, previousTables, sba);
    }

    // Encode a basic VLC encoding
    EncoderFrame::SpectralBlocksArray& sba = frame.spectralBlocks;
    sba.codingMode = EncoderFrame::CodingMode::VariableLength;
    // TODO: pass in the spectrum encoding type and other options
    // Note: minimum 1 spectral block, max 32 (indices 0 to 31)
    int numBlocks = 32;
    sba.blocks.resize(numBlocks);
    for (int blockIndex=0; blockIndex<numBlocks; ++blockIndex) {
      // The BFU start and size are from a lookup table
      EncoderFrame::SpectralBlock& b = sba.blocks[blockIndex];
      constants.getSpectralSubbandOffsets(blockIndex, b.bfuStartFrequency, b.bfuNumFrequencies);
      // Determine the scale factor and table to use
      float maxAbsValue = EncodingAlgorithms::getAbsMax(spectrumData, b.bfuStartFrequency, b.bfuNumFrequencies);
      b.scaleFactorIndex = EncodingAlgorithms::selectScaleFactorIndex(constants, maxAbsValue);
      b.tableSelector = 4; // Just picking a quantization table to start with
      // Encode the mantissas
      if (!EncodingAlgorithms::encodeMantissas(
        constants, ec,
        spectrumData, b.bfuStartFrequency, b.bfuNumFrequencies,
        sba.codingMode, b.scaleFactorIndex, b.tableSelector, b.values)) {
        return false;
      }
    }
    // If the encoding goes over the bit budget, trim blocks off the high end until it fits
    while (sba.blocks.size() > 1 && frame.calculateFrameSizeBits(constants) > frameMaxSizeBits) {
      sba.blocks.resize(sba.blocks.size() - 1);
    }
    return true;
  }

  bool EncoderMain::EncodingAttempt::encodeSoundUnitToBytes(const Atrac3::Atrac3Constants& constants) {
    outputBytes.clear();
    outputBytes.reserve(maxBlockSizeBytes);
    BufferBitstreamWriter writer(outputBytes);
    bool ok = outputLp2FrameToWriter(constants, frame, maxBlockSizeBytes * 8, writer);
    //printBuffer(outputBytes, 16);
    return ok;
  }

} // namespace
