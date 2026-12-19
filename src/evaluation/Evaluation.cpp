#include <cmath>
#include <algorithm>
#include <cstdio>
#include "Evaluation.h"
#include "psychoacoustics/Psychoacoustics.h"
#include "io/WavFile.h"
#include "dsp/FFT.h"
#include "util/Logging.h"
#include "util/MathUtil.h"

namespace Evaluation {

  float getRootMeanSquared(const float* values, int startOffset, int numValues) {
    if (numValues <= 0) {
      return 0.0f;
    }
    float sum = 0.0f;
    float oneOverN = 1.0f / static_cast<float>(numValues);
    for (int i=0; i<numValues; ++i) {
      float v = values[startOffset+i];
      sum += (v*v*oneOverN);
    }
    return std::sqrtf(sum);
  }

  namespace {
    constexpr const char* kLogCategory = "Evaluation";
    // Floor applied to a linear-domain magnitude difference before taking a log, so two nearly
    // (or exactly) identical magnitudes don't produce -infinity dB
    constexpr float kMinLinearMagnitudeDifference = 1e-6f;
    // Number of source samples per channel given to the psychoacoustic model at a time
    constexpr size_t kModelInputChunkSamples = 4096;

    using Psychoacoustics::LoudnessCalibration;

    // Periodic Hann window (sums to fftSize/2 gain for a coherent tone, used to normalize FFT bins
    // back to their approximate input amplitude)
    FloatArray makeHannWindow(int n) {
      FloatArray window(n);
      for (int i = 0; i < n; ++i) {
        window[i] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(n)));
      }
      return window;
    }

    // Compute one frame's windowed FFT, in raw (unnormalized) complex digital-sample-amplitude
    // units - i.e. the same amplitude scale as the original 16-bit PCM samples, not yet reduced
    // to a magnitude or converted to decibels.
    // @param samples Source channel samples (full length, not just this frame)
    // @param frameStart Offset into samples where this analysis frame begins
    // @param window Analysis window, its size determines the FFT size
    // @param outRealSampleAmplitude Result buffer (size fftSize), real component per FFT bin
    // @param outImagSampleAmplitude Result buffer (size fftSize), imaginary component per FFT bin
    void computeWindowedFftBins(
        const FloatArray& samples, size_t frameStart, const FloatArray& window,
        FloatArray& outRealSampleAmplitude, FloatArray& outImagSampleAmplitude) {
      int fftSize = static_cast<int>(window.size());
      outRealSampleAmplitude.resize(fftSize);
      outImagSampleAmplitude.assign(fftSize, 0.0f);
      copyWindowedArrayValues(&samples[frameStart], window.data(), outRealSampleAmplitude.data(), fftSize);
      FFT::forwardFFT(outRealSampleAmplitude.data(), outImagSampleAmplitude.data(), fftSize);
    }

    // Convert an entire complex FFT spectrum (as produced by computeWindowedFftBins) to the
    // loudness of each bin in dB SPL. Used for both the source and encoded spectrums.
    // @param realSampleAmplitude Real components of the FFT bins, digital-sample-amplitude units
    // @param imagSampleAmplitude Imaginary components of the FFT bins, digital-sample-amplitude units
    // @param numBins Number of bins to convert (starting at index 0 of the input arrays)
    // @param windowGain Normalization factor (sum of window coefficients / 2) for a coherent tone
    // @param calibration Converts the normalized amplitudes to dB SPL
    // @param outDbSpl Result buffer of size numBins, loudness in dB SPL per bin
    void fftSpectrumToDbSpl(
        const FloatArray& realSampleAmplitude, const FloatArray& imagSampleAmplitude, int numBins,
        float windowGain, const LoudnessCalibration& calibration, FloatArray& outDbSpl) {
      outDbSpl.resize(numBins);
      for (int i = 0; i < numBins; ++i) {
        float magnitude = calculateMagnitude(realSampleAmplitude[i], imagSampleAmplitude[i]) / windowGain;
        outDbSpl[i] = calibration.amplitudeToDbSpl(magnitude);
      }
    }

    // Convert two magnitude readings (already in dB SPL) into the loudness, in dB SPL, of the
    // difference between them - i.e. how much louder or quieter that frequency became, not a
    // phase-aware complex difference. This intentionally discards phase: human hearing is largely
    // insensitive to the phase of steady-state content (a pure time delay, for example, changes
    // only phase and is inaudible on its own), so comparing magnitudes is the perceptually
    // meaningful measurement, and it's naturally robust to small sample misalignment between the
    // two files being compared, unlike a complex/phase-aware difference would be.
    // The conversion happens in linear amplitude space, not dB space, because dB values don't
    // subtract directly (dB(A) - dB(B) != dB(A - B)). The physical reference pressure cancels out
    // of the algebra, so no re-calibration constant is needed even though both inputs are already
    // calibrated dB SPL values.
    // @param sourceMagnitudeDbSpl Loudness of the source signal at this frequency, in dB SPL
    // @param encodedMagnitudeDbSpl Loudness of the encoded signal at this frequency, in dB SPL
    // @return Loudness, in dB SPL, of the magnitude difference between the two
    float dbSplMagnitudeDifferenceToDbSpl(float sourceMagnitudeDbSpl, float encodedMagnitudeDbSpl) {
      float sourceLinearMagnitude = decibelsToGain(sourceMagnitudeDbSpl);
      float encodedLinearMagnitude = decibelsToGain(encodedMagnitudeDbSpl);
      float linearMagnitudeDifference = std::max(
        std::fabs(sourceLinearMagnitude - encodedLinearMagnitude), kMinLinearMagnitudeDifference);
      return gainToDecibels(linearMagnitudeDifference);
    }

    // Array form of dbSplMagnitudeDifferenceToDbSpl: converts two entire dB SPL spectrums (as
    // produced by fftSpectrumToDbSpl) into the per-bin loudness of their magnitude difference.
    // @param sourceMagnitudesDbSpl Source spectrum loudness per bin, in dB SPL (size numBins)
    // @param encodedMagnitudesDbSpl Encoded spectrum loudness per bin, in dB SPL (size numBins)
    // @param numBins Number of bins to compute
    // @param outErrorDbSpl Result buffer of size numBins, loudness of the error signal in dB SPL per bin
    void dbSplMagnitudeDifferenceToDbSpl(
        const FloatArray& sourceMagnitudesDbSpl, const FloatArray& encodedMagnitudesDbSpl, int numBins,
        FloatArray& outErrorDbSpl) {
      outErrorDbSpl.resize(numBins);
      for (int i = 0; i < numBins; ++i) {
        outErrorDbSpl[i] = dbSplMagnitudeDifferenceToDbSpl(sourceMagnitudesDbSpl[i], encodedMagnitudesDbSpl[i]);
      }
    }

    // Get the audible error in dB for one FFT bin: how far the loudness of the magnitude
    // difference between the source and encoded bins exceeds the threshold
    // @param source*, encoded* Complex FFT bin values, normalized to amplitude units (a sine of
    //   amplitude A reads A)
    // @param thresholdDbSpl The perceptual threshold at this bin, in dB SPL
    // @param calibration Converts the amplitudes to dB SPL
    float computeFftBinErrorDb(
      const float sourceReal, const float sourceImag,
      const float encodedReal, const float encodedImag,
      const float thresholdDbSpl, const LoudnessCalibration& calibration, bool shouldLog) {

      // Magnitude difference (phase ignored, see dbSplMagnitudeDifferenceToDbSpl)
      const float sourceMag = calculateMagnitude(sourceReal, sourceImag);
      const float encodedMag = calculateMagnitude(encodedReal, encodedImag);
      const float errMag = std::abs(sourceMag - encodedMag);
      const float errDbSpl = calibration.amplitudeToDbSpl(errMag);
      const float audibleErrDb = Psychoacoustics::perceptualErrorAboveThresholdDb(errDbSpl, thresholdDbSpl);

      if (shouldLog) {
        LogInfo(kLogCategory, "source:  (%0.02f, %0.02f, mag %0.02f, %0.1f dB SPL)",
          sourceReal, sourceImag, sourceMag, calibration.amplitudeToDbSpl(sourceMag));
        LogInfo(kLogCategory, "encoded: (%0.02f, %0.02f, mag %0.02f, %0.1f dB SPL)",
          encodedReal, encodedImag, encodedMag, calibration.amplitudeToDbSpl(encodedMag));
        LogInfo(kLogCategory, "errMag %0.02f, errDbFS %0.01f, errDbSpl %0.01f, threshold %0.01f dB SPL, audibleErrDb %0.01f",
          errMag, calibration.amplitudeToDbFS(errMag), errDbSpl, thresholdDbSpl, audibleErrDb);
      }
      return audibleErrDb;
    }

    void computeFftBinErrorsDb(
        const FloatArray& sourceReal, const FloatArray& sourceImag,
        const FloatArray& encodedReal, const FloatArray& encodedImag,
        const float* thresholdDbSpl, const LoudnessCalibration& calibration,
        int numBins, float gainScale,
        FloatArray& outErrorDb, bool shouldLog) {
      outErrorDb.resize(numBins);
      for (int i=0; i<numBins; ++i) {
        outErrorDb[i] = computeFftBinErrorDb(
          sourceReal[i] * gainScale, sourceImag[i] * gainScale,
          encodedReal[i] * gainScale, encodedImag[i] * gainScale,
          thresholdDbSpl[i], calibration, shouldLog && i==5);
      }
    }

    // PEAQ-style band analysis (see PerceptualComparisonResult::totalNoiseToMaskDb)
    constexpr float kBandWidthBark = 0.25f;
    constexpr float kLowestBandHz = 80.0f;
    constexpr float kHighestBandHz = 18000.0f;
    // A frame is distorted when its worst band's noise is this far over the mask
    constexpr float kDistortedNoiseToMaskDb = 1.5f;
    // Bandwidth: how far above the absolute threshold the source and the encoded audio must be for
    // a bin to count as reached, and how wide the source must reach for a frame to count
    constexpr float kReferenceBandwidthMarginDb = 10.0f;
    constexpr float kEncodedBandwidthMarginDb = 5.0f;
    constexpr float kMinMeasuredBandwidthHz = 8000.0f;

    // One quarter-Bark band of FFT bins. FFT bin k covers [(k - 0.5), (k + 0.5)] bin widths, and
    // contributes the fraction of that range which falls inside the band. At low frequencies a
    // band is narrower than a bin, so several bands share one bin: they then all report that bin's
    // noise-to-mask ratio, which keeps every critical band's weight equal
    struct NoiseToMaskBand {
      int firstBin = 0;
      FloatArray binFractions;
    };

    std::vector<NoiseToMaskBand> buildNoiseToMaskBands(uint32_t sampleRate, int fftSize) {
      std::vector<NoiseToMaskBand> bands;
      const float binHz = static_cast<float>(sampleRate) / static_cast<float>(fftSize);
      const float topHz = std::min(kHighestBandHz, 0.5f * static_cast<float>(sampleRate));
      const float topBark = Psychoacoustics::hzToBark(topHz);
      for (float lowBark = Psychoacoustics::hzToBark(kLowestBandHz); lowBark < topBark; lowBark += kBandWidthBark) {
        const float lowHz = Psychoacoustics::barkToHz(lowBark);
        const float highHz = Psychoacoustics::barkToHz(std::min(lowBark + kBandWidthBark, topBark));
        NoiseToMaskBand band;
        band.firstBin = static_cast<int>(std::floor(lowHz / binHz + 0.5f));
        const int lastBin = std::min(fftSize / 2, static_cast<int>(std::floor(highHz / binHz + 0.5f)));
        for (int k = band.firstBin; k <= lastBin; ++k) {
          const float overlapHz = std::min(highHz, (k + 0.5f) * binHz) - std::max(lowHz, (k - 0.5f) * binHz);
          band.binFractions.push_back(std::max(0.0f, overlapHz / binHz));
        }
        bands.push_back(std::move(band));
      }
      return bands;
    }

    // Noise-to-mask ratio of one frame of one channel
    // @param noiseEnergy Per bin: squared magnitude difference between source and encoded
    // @param maskEnergy Per bin: squared amplitude of the masking threshold
    // @param outMeanRatio Mean over bands of the (linear) noise-to-mask energy ratio
    // @param outWorstRatio The largest band's ratio
    void measureFrameNoiseToMask(const std::vector<NoiseToMaskBand>& bands,
        const FloatArray& noiseEnergy, const FloatArray& maskEnergy,
        double& outMeanRatio, double& outWorstRatio) {
      double sum = 0.0;
      outWorstRatio = 0.0;
      for (const NoiseToMaskBand& band : bands) {
        double noise = 0.0, mask = 0.0;
        for (size_t j = 0; j < band.binFractions.size(); ++j) {
          noise += band.binFractions[j] * noiseEnergy[band.firstBin + j];
          mask += band.binFractions[j] * maskEnergy[band.firstBin + j];
        }
        const double ratio = mask > 0.0 ? noise / mask : 0.0;
        sum += ratio;
        outWorstRatio = std::max(outWorstRatio, ratio);
      }
      outMeanRatio = bands.empty() ? 0.0 : sum / static_cast<double>(bands.size());
    }

    // Audible bandwidth of one frame of one channel, as FFT bin indices (see
    // PerceptualComparisonResult::bandwidthHz); both are -1 if the source doesn't reach the
    // minimum measured bandwidth
    void measureFrameBandwidth(const FloatArray& sourceDbSpl, const FloatArray& encodedDbSpl,
        const FloatArray& absoluteThresholdDbSpl, int minBin, int& outReferenceBin, int& outEncodedBin) {
      outReferenceBin = -1;
      outEncodedBin = -1;
      for (int k = static_cast<int>(sourceDbSpl.size()) - 1; k > minBin; --k) {
        if (sourceDbSpl[k] >= absoluteThresholdDbSpl[k] + kReferenceBandwidthMarginDb) {
          outReferenceBin = k;
          break;
        }
      }
      if (outReferenceBin < 0) {
        return;
      }
      outEncodedBin = 0;
      for (int k = outReferenceBin; k > 0; --k) {
        if (encodedDbSpl[k] >= absoluteThresholdDbSpl[k] + kEncodedBandwidthMarginDb) {
          outEncodedBin = k;
          break;
        }
      }
    }

  }

  Psychoacoustics::FrequencyGrid getComparisonFrequencyGrid(uint32_t sampleRate, const PerceptualComparisonOptions& options) {
    return Psychoacoustics::FrequencyGrid::fftBins(static_cast<int>(sampleRate), options.fftSize);
  }

  std::unique_ptr<Psychoacoustics::IPsychoacousticModel> createComparisonModel(
      Psychoacoustics::PsychoacousticModelType type,
      const Psychoacoustics::LoudnessCalibration& calibration,
      uint32_t sampleRate,
      const PerceptualComparisonOptions& options,
      const Psychoacoustics::DynamicMaskingModelOptions* maskingOptions) {
    return Psychoacoustics::createPsychoacousticModel(type, ArrayPool::create(), calibration,
      static_cast<int>(sampleRate), getComparisonFrequencyGrid(sampleRate, options), maskingOptions);
  }

  bool perceptuallyCompareAudio(
      const std::vector<FloatArray>& sourceChannels,
      const std::vector<FloatArray>& encodedChannels,
      uint32_t sampleRate,
      const PerceptualComparisonOptions& options,
      Psychoacoustics::IPsychoacousticModel& model,
      PerceptualComparisonResult& result) {
    result = PerceptualComparisonResult();
    result.options = options;

    // Verify options are valid
    // The FFT is radix-2, so it only works on power-of-two sizes
    if (options.fftSize < 2 || (options.fftSize & (options.fftSize - 1)) != 0) {
      LogError(kLogCategory, "fftSize must be a power of two, at least 2 (got %d)", options.fftSize);
      return false;
    }
    if (options.overlapFraction < 0.0f || options.overlapFraction >= 1.0f) {
      LogError(kLogCategory, "overlapFraction must be in [0, 1) (got %f)", options.overlapFraction);
      return false;
    }

    // Verify the inputs are valid and compatible for comparison
    if (sourceChannels.empty()) {
      LogError(kLogCategory, "No audio channels to compare");
      return false;
    }
    if (sourceChannels.size() > Psychoacoustics::IPsychoacousticModel::kNumChannels) {
      LogError(kLogCategory, "Only mono and stereo audio can be compared (got %d channels)",
        (int)sourceChannels.size());
      return false;
    }
    if (sourceChannels.size() != encodedChannels.size()) {
      LogError(kLogCategory, "Audio has different channel counts (%d vs %d)",
        (int)sourceChannels.size(), (int)encodedChannels.size());
      return false;
    }
    if (sampleRate == 0) {
      LogError(kLogCategory, "Sample rate must be positive");
      return false;
    }
    const Psychoacoustics::FrequencyGrid expectedGrid = getComparisonFrequencyGrid(sampleRate, options);
    const Psychoacoustics::FrequencyGrid& modelGrid = model.getFrequencyGrid();
    if (model.getSampleRate() != static_cast<int>(sampleRate) || modelGrid.count != expectedGrid.count ||
        modelGrid.firstHz != expectedGrid.firstHz || modelGrid.spacingHz != expectedGrid.spacingHz) {
      LogError(kLogCategory, "The psychoacoustic model's sample rate or frequency grid doesn't match "
        "the comparison (create it with createComparisonModel)");
      return false;
    }
    const LoudnessCalibration& calibration = model.getCalibration();

    size_t numChannels = sourceChannels.size();
    size_t sourceNumSamples = sourceChannels[0].size();
    size_t encodedNumSamples = encodedChannels[0].size();
    for (size_t ch = 1; ch < numChannels; ++ch) {
      sourceNumSamples = std::min(sourceNumSamples, sourceChannels[ch].size());
      encodedNumSamples = std::min(encodedNumSamples, encodedChannels[ch].size());
    }
    // Line up the encoded audio with the source
    int delay = options.encodedDelaySamples;
    bool isInverted = false;
    if (options.autoAlign) {
      if (!findEncodedDelay(sourceChannels, encodedChannels, options.maxAutoAlignSamples, delay, isInverted)) {
        LogWarning(kLogCategory, "Unable to find the encoded audio's delay, assuming none");
        delay = 0;
      }
      LogVerbose(kLogCategory, "Encoded audio delay: %d samples%s", delay, isInverted ? " (polarity inverted)" : "");
    }
    const size_t sourceStart = delay < 0 ? static_cast<size_t>(-delay) : 0;
    const size_t encodedStart = delay > 0 ? static_cast<size_t>(delay) : 0;
    if (sourceStart >= sourceNumSamples || encodedStart >= encodedNumSamples) {
      LogError(kLogCategory, "The encoded audio's delay (%d samples) leaves nothing to compare", delay);
      return false;
    }
    size_t numSamples = std::min(sourceNumSamples - sourceStart, encodedNumSamples - encodedStart);
    if (sourceNumSamples - sourceStart != encodedNumSamples - encodedStart) {
      // A delayed decoder's output is usually a little longer, so only flag a mismatch beyond that
      const bool isExpected = (delay != 0);
      if (isExpected) {
        LogVerbose(kLogCategory, "Comparing %d samples (source %d, encoded %d, delay %d)",
          (int)numSamples, (int)sourceNumSamples, (int)encodedNumSamples, delay);
      } else {
        LogWarning(kLogCategory,
          "Source and encoded audio have different lengths (%d vs %d samples), comparing the first %d samples",
          (int)sourceNumSamples, (int)encodedNumSamples, (int)numSamples);
      }
    }

    result.sampleRate = sampleRate;
    result.numChannels = static_cast<uint32_t>(numChannels);
    result.numSamplesAnalyzed = numSamples;
    result.encodedDelaySamples = delay;
    result.isEncodedInverted = isInverted;

    // Perform the comparison with overlapping windows
    int fftSize = options.fftSize;
    if (numSamples < static_cast<size_t>(fftSize)) {
      LogError(kLogCategory, "Not enough samples (%d) for a single analysis frame of size %d",
        (int)numSamples, fftSize);
      return false;
    }
    int hopSize = std::max(1, static_cast<int>(fftSize * (1.0f - options.overlapFraction)));
    int numBins = fftSize / 2 + 1;

    FloatArray window = makeHannWindow(fftSize);
    float windowSum = 0.0f;
    for (float w : window) {
      windowSum += w;
    }
    float windowGain = windowSum / 2.0f;

    result.hopSize = hopSize;
    result.frequenciesHz = Psychoacoustics::generateFftFrequencyLookupTable(result.sampleRate, fftSize);
    result.thresholdDbSpl = model.getAbsoluteThresholdsDbSpl();
    result.modelName = model.getName();
    result.fullScaleDbSpl = calibration.fullScaleDbSpl;

    // Feed the source audio (the masker) to the model until it's ready through endSample
    size_t numSamplesFedToModel = 0;
    auto prepareModelThrough = [&](size_t endSample) {
      while (!model.isReadyThrough(static_cast<int64_t>(endSample))) {
        if (numSamplesFedToModel >= numSamples) {
          model.processStreamEnd();
          break;
        }
        const size_t chunkSize = std::min(kModelInputChunkSamples, numSamples - numSamplesFedToModel);
        const float* left = &sourceChannels[0][sourceStart + numSamplesFedToModel];
        const float* right = &sourceChannels[numChannels > 1 ? 1 : 0][sourceStart + numSamplesFedToModel];
        model.processStereoInput(left, right, chunkSize);
        numSamplesFedToModel += chunkSize;
      }
    };

    // Allocate and calculate the spectrums in dB SPL, and error in dB
    FloatArray sourceReal, sourceImag, encodedReal, encodedImag;
    FloatArray sourceDbSpl, encodedDbSpl, errorSignalDbSpl, perBinErrorDb(numBins), frameErrorDb(numBins);
    FloatArray frameSourceDbSpl(numBins), frameEncodedDbSpl(numBins), frameThresholdDbSpl(numBins);
    // PEAQ-style band analysis setup
    const std::vector<NoiseToMaskBand> noiseToMaskBands = buildNoiseToMaskBands(result.sampleRate, fftSize);
    const float binHz = static_cast<float>(result.sampleRate) / static_cast<float>(fftSize);
    const int minBandwidthBin = static_cast<int>(kMinMeasuredBandwidthHz / binHz);
    FloatArray noiseEnergy(numBins), maskEnergy(numBins);
    double noiseToMaskSum = 0.0, distortedSum = 0.0, referenceBandwidthSum = 0.0, bandwidthSum = 0.0;
    size_t bandwidthCount = 0;

    int frameIndex = 0;
    float channelScale = 1.0f / static_cast<float>(numChannels); // average error if stereo channels
    for (size_t frameStart = 0; frameStart + fftSize <= numSamples; frameStart += hopSize, ++frameIndex) {
      std::fill(frameErrorDb.begin(), frameErrorDb.end(), 0.0f);
      std::fill(frameSourceDbSpl.begin(), frameSourceDbSpl.end(), 0.0f);
      std::fill(frameEncodedDbSpl.begin(), frameEncodedDbSpl.end(), 0.0f);
      std::fill(frameThresholdDbSpl.begin(), frameThresholdDbSpl.end(), 0.0f);
      const size_t frameEnd = frameStart + fftSize;
      prepareModelThrough(frameEnd);
      double frameNoiseToMask = 0.0, frameDistorted = 0.0, frameReferenceBandwidthHz = 0.0, frameBandwidthHz = 0.0;
      int frameBandwidthChannels = 0;
      for (size_t ch = 0; ch < numChannels; ++ch) {
        FloatArrayPtr thresholdDbSpl = model.getThresholdsDbSpl(
          static_cast<int>(ch), static_cast<int64_t>(frameStart), static_cast<int64_t>(frameEnd));
        computeWindowedFftBins(sourceChannels[ch], sourceStart + frameStart, window, sourceReal, sourceImag);
        computeWindowedFftBins(encodedChannels[ch], encodedStart + frameStart, window, encodedReal, encodedImag);

        // Loudness of the source and encoded signals themselves, in dB SPL (kept for display/JSON)
        fftSpectrumToDbSpl(sourceReal, sourceImag, numBins, windowGain, calibration, sourceDbSpl);
        fftSpectrumToDbSpl(encodedReal, encodedImag, numBins, windowGain, calibration, encodedDbSpl);


        /*
        // Loudness of the error signal, in dB SPL, from the magnitude difference (phase ignored)
        dbSplMagnitudeDifferenceToDbSpl(sourceDbSpl, encodedDbSpl, numBins, errorSignalDbSpl);
        Psychoacoustics::perceptualErrorAboveThresholdDb(
          numBins,
          errorSignalDbSpl.data(),
          athDbSpl.data(), perBinErrorDb.data());
        */
        const float amplitudeScale = 1.0f / windowGain;
        const bool shouldLog = (ch==0 && frameIndex==910);
        computeFftBinErrorsDb(
          sourceReal, sourceImag, encodedReal, encodedImag,
          thresholdDbSpl->data(), calibration,
          numBins, amplitudeScale,
          perBinErrorDb, shouldLog);


        // PEAQ-style noise-to-mask per quarter-Bark band, and audible bandwidth
        for (int i = 0; i < numBins; ++i) {
          const float sourceMagnitude = calculateMagnitude(sourceReal[i], sourceImag[i]) * amplitudeScale;
          const float encodedMagnitude = calculateMagnitude(encodedReal[i], encodedImag[i]) * amplitudeScale;
          const float noiseMagnitude = sourceMagnitude - encodedMagnitude;
          const float maskMagnitude = calibration.dbSplToAmplitude((*thresholdDbSpl)[i]);
          noiseEnergy[i] = noiseMagnitude * noiseMagnitude;
          maskEnergy[i] = maskMagnitude * maskMagnitude;
        }
        double meanRatio = 0.0, worstRatio = 0.0;
        measureFrameNoiseToMask(noiseToMaskBands, noiseEnergy, maskEnergy, meanRatio, worstRatio);
        frameNoiseToMask += meanRatio * channelScale;
        if (worstRatio > std::pow(10.0, kDistortedNoiseToMaskDb / 10.0)) {
          frameDistorted += channelScale;
        }
        int referenceBin = -1, encodedBin = -1;
        measureFrameBandwidth(sourceDbSpl, encodedDbSpl, result.thresholdDbSpl, minBandwidthBin,
          referenceBin, encodedBin);
        if (referenceBin >= 0) {
          frameReferenceBandwidthHz += referenceBin * binHz;
          frameBandwidthHz += encodedBin * binHz;
          ++frameBandwidthChannels;
        }

        for (int i = 0; i < numBins; ++i) {
          frameErrorDb[i] += perBinErrorDb[i] * channelScale;
          frameSourceDbSpl[i] += sourceDbSpl[i] * channelScale;
          frameEncodedDbSpl[i] += encodedDbSpl[i] * channelScale;
          frameThresholdDbSpl[i] += (*thresholdDbSpl)[i] * channelScale;
        }
        // The next frame starts one hop later
        model.discardBefore(static_cast<int>(ch), static_cast<int64_t>(frameStart + hopSize));
      }

      // Return result
      FramePerceptualError frameResult;
      frameResult.frameIndex = frameIndex;
      frameResult.startSample = sourceStart + frameStart;
      frameResult.rmseDb = getRootMeanSquared(frameErrorDb.data(), 0, numBins);
      frameResult.noiseToMaskDb = static_cast<float>(10.0 * std::log10(std::max(frameNoiseToMask, 1e-12)));
      frameResult.distortedFraction = static_cast<float>(frameDistorted);
      noiseToMaskSum += frameNoiseToMask;
      distortedSum += frameDistorted;
      if (frameBandwidthChannels > 0) {
        frameResult.referenceBandwidthHz = static_cast<float>(frameReferenceBandwidthHz / frameBandwidthChannels);
        frameResult.bandwidthHz = static_cast<float>(frameBandwidthHz / frameBandwidthChannels);
        referenceBandwidthSum += frameResult.referenceBandwidthHz;
        bandwidthSum += frameResult.bandwidthHz;
        ++bandwidthCount;
      }
      if (options.storePerBinSpectrums) {
        frameResult.sourceDbSpl = frameSourceDbSpl;
        frameResult.encodedDbSpl = frameEncodedDbSpl;
        frameResult.thresholdDbSpl = frameThresholdDbSpl;
        frameResult.errorDb = frameErrorDb;
      }
      result.frames.push_back(frameResult);
    }

    FloatArray allFrameRmseDb(result.frames.size());
    for (size_t i = 0; i < result.frames.size(); ++i) {
      allFrameRmseDb[i] = result.frames[i].rmseDb;
    }
    result.overallRmseDb = getRootMeanSquared(allFrameRmseDb.data(), 0, static_cast<int>(allFrameRmseDb.size()));
    const double numFrames = static_cast<double>(std::max<size_t>(1, result.frames.size()));
    result.totalNoiseToMaskDb = static_cast<float>(10.0 * std::log10(std::max(noiseToMaskSum / numFrames, 1e-12)));
    result.distortedFrameFraction = static_cast<float>(distortedSum / numFrames);
    if (bandwidthCount > 0) {
      result.referenceBandwidthHz = static_cast<float>(referenceBandwidthSum / bandwidthCount);
      result.bandwidthHz = static_cast<float>(bandwidthSum / bandwidthCount);
    }

    measureFlutter(sourceChannels, sourceStart, encodedChannels, encodedStart, numSamples, sampleRate,
      calibration, result);

    return true;
  }

  bool findEncodedDelay(
      const std::vector<FloatArray>& sourceChannels,
      const std::vector<FloatArray>& encodedChannels,
      int maxDelaySamples,
      int& outDelaySamples,
      bool& outIsInverted) {
    outDelaySamples = 0;
    outIsInverted = false;
    if (sourceChannels.empty() || encodedChannels.empty() || maxDelaySamples < 0) {
      return false;
    }
    size_t sourceLength = sourceChannels[0].size(), encodedLength = encodedChannels[0].size();
    for (const FloatArray& c : sourceChannels) sourceLength = std::min(sourceLength, c.size());
    for (const FloatArray& c : encodedChannels) encodedLength = std::min(encodedLength, c.size());

    // Correlate a source segment against the encoded audio around the same position
    constexpr size_t kSegmentLength = 131072; // about 3 seconds at 44.1 kHz
    const size_t maxDelay = static_cast<size_t>(maxDelaySamples);
    const size_t start = std::max(maxDelay, sourceLength / 3);
    if (start + kSegmentLength > sourceLength) {
      return false;
    }
    size_t fftSize = 2;
    while (fftSize < kSegmentLength + 2 * maxDelay) {
      fftSize *= 2;
    }
    // Sum the channels (mono), so the search runs once
    auto monoSample = [](const std::vector<FloatArray>& channels, size_t i) {
      float sum = 0.0f;
      for (const FloatArray& c : channels) sum += c[i];
      return sum;
    };
    FloatArray sourceReal(fftSize, 0.0f), sourceImag(fftSize, 0.0f);
    FloatArray encodedReal(fftSize, 0.0f), encodedImag(fftSize, 0.0f);
    for (size_t i = 0; i < kSegmentLength; ++i) {
      sourceReal[i] = monoSample(sourceChannels, start + i);
    }
    // encodedReal[k] is encoded sample (start - maxDelay + k)
    for (size_t k = 0; k < kSegmentLength + 2 * maxDelay; ++k) {
      const size_t i = start - maxDelay + k;
      if (i < encodedLength) {
        encodedReal[k] = monoSample(encodedChannels, i);
      }
    }
    // Cross-correlation by FFT: r[k] = sum over i of source[i] * encoded[i + k], from conj(S) * E
    const int n = static_cast<int>(fftSize);
    FFT::forwardFFT(sourceReal.data(), sourceImag.data(), n);
    FFT::forwardFFT(encodedReal.data(), encodedImag.data(), n);
    for (int i = 0; i < n; ++i) {
      const float re = sourceReal[i] * encodedReal[i] + sourceImag[i] * encodedImag[i];
      const float im = sourceReal[i] * encodedImag[i] - sourceImag[i] * encodedReal[i];
      encodedReal[i] = re;
      encodedImag[i] = im;
    }
    FFT::inverseFFT(encodedReal.data(), encodedImag.data(), n);
    float best = 0.0f;
    int bestK = -1;
    for (int k = 0; k <= 2 * maxDelaySamples; ++k) {
      if (std::fabs(encodedReal[k]) > std::fabs(best)) {
        best = encodedReal[k];
        bestK = k;
      }
    }
    if (bestK < 0) {
      return false;
    }
    outDelaySamples = bestK - maxDelaySamples;
    outIsInverted = (best < 0.0f);
    return true;
  }

  void measureFlutter(
      const std::vector<FloatArray>& sourceChannels, size_t sourceStart,
      const std::vector<FloatArray>& encodedChannels, size_t encodedStart,
      size_t numSamples, uint32_t sampleRate,
      const LoudnessCalibration& calibration,
      PerceptualComparisonResult& result) {
    constexpr int kFftSize = 2048;
    constexpr int kHopSize = 512;
    constexpr int kBinsPerBand = 8; // 172 Hz at 44.1 kHz
    constexpr float kAudibleRangeDb = 45.0f;
    constexpr float kMinBandDbSpl = 20.0f;
    const float regionEdgesHz[] = {0.0f, 500.0f, 2000.0f, 5000.0f, 10000.0f, 16000.0f};
    constexpr int kNumRegions = 5;

    result.flutterDb = 0.0f;
    result.flutterRegions.clear();
    for (int r = 0; r < kNumRegions; ++r) {
      PerceptualComparisonResult::FlutterRegion region;
      region.lowHz = regionEdgesHz[r];
      region.highHz = regionEdgesHz[r + 1];
      result.flutterRegions.push_back(region);
    }
    if (numSamples < static_cast<size_t>(kFftSize) || sampleRate == 0) {
      return;
    }

    const FloatArray window = makeHannWindow(kFftSize);
    float windowSum = 0.0f;
    for (float w : window) windowSum += w;
    const float windowGain = windowSum / 2.0f;
    const int numBands = (kFftSize / 2 - 1) / kBinsPerBand;
    const float binHz = static_cast<float>(sampleRate) / static_cast<float>(kFftSize);
    std::vector<int> bandRegion(numBands, -1);
    for (int b = 0; b < numBands; ++b) {
      const float centerHz = (1.0f + kBinsPerBand * (b + 0.5f)) * binHz;
      for (int r = 0; r < kNumRegions; ++r) {
        if (centerHz >= regionEdgesHz[r] && centerHz < regionEdgesHz[r + 1]) bandRegion[b] = r;
      }
    }

    double totalSum = 0.0;
    size_t totalCount = 0;
    std::vector<double> regionSum(kNumRegions, 0.0);
    std::vector<size_t> regionCount(kNumRegions, 0);
    FloatArray sourceReal, sourceImag, encodedReal, encodedImag;
    FloatArray levelDiffDb(numBands), previousDiffDb(numBands), sourceBandDb(numBands);
    std::vector<bool> isAudible(numBands), wasAudible(numBands);
    for (size_t ch = 0; ch < sourceChannels.size(); ++ch) {
      std::fill(wasAudible.begin(), wasAudible.end(), false);
      for (size_t t = 0; t + kFftSize <= numSamples; t += kHopSize) {
        computeWindowedFftBins(sourceChannels[ch], sourceStart + t, window, sourceReal, sourceImag);
        computeWindowedFftBins(encodedChannels[ch], encodedStart + t, window, encodedReal, encodedImag);
        float loudestDb = -1000.0f;
        for (int b = 0; b < numBands; ++b) {
          double sourcePower = 0.0, encodedPower = 0.0;
          for (int i = 1 + b * kBinsPerBand; i < 1 + (b + 1) * kBinsPerBand; ++i) {
            sourcePower += sourceReal[i] * sourceReal[i] + sourceImag[i] * sourceImag[i];
            encodedPower += encodedReal[i] * encodedReal[i] + encodedImag[i] * encodedImag[i];
          }
          // Per-bin RMS magnitude, normalized so a sine of amplitude A reads A
          const float sourceMagnitude = static_cast<float>(std::sqrt(sourcePower / kBinsPerBand)) / windowGain;
          const float encodedMagnitude = static_cast<float>(std::sqrt(encodedPower / kBinsPerBand)) / windowGain;
          sourceBandDb[b] = calibration.amplitudeToDbSpl(sourceMagnitude);
          levelDiffDb[b] = calibration.amplitudeToDbSpl(encodedMagnitude) - sourceBandDb[b];
          loudestDb = std::max(loudestDb, sourceBandDb[b]);
        }
        for (int b = 0; b < numBands; ++b) {
          isAudible[b] = sourceBandDb[b] >= loudestDb - kAudibleRangeDb && sourceBandDb[b] >= kMinBandDbSpl;
          if (isAudible[b] && wasAudible[b]) {
            const double jump = std::fabs(levelDiffDb[b] - previousDiffDb[b]);
            totalSum += jump;
            ++totalCount;
            if (bandRegion[b] >= 0) {
              regionSum[bandRegion[b]] += jump;
              ++regionCount[bandRegion[b]];
            }
          }
        }
        std::swap(previousDiffDb, levelDiffDb);
        std::swap(wasAudible, isAudible);
      }
    }
    result.flutterDb = totalCount > 0 ? static_cast<float>(totalSum / totalCount) : 0.0f;
    for (int r = 0; r < kNumRegions; ++r) {
      result.flutterRegions[r].flutterDb = regionCount[r] > 0 ?
        static_cast<float>(regionSum[r] / regionCount[r]) : 0.0f;
    }
  }

  ComparisonSummary summarizeComparison(const PerceptualComparisonResult& result) {
    ComparisonSummary summary;
    const size_t numFrames = result.frames.size();
    summary.overallRmseDb = result.overallRmseDb;
    if (numFrames == 0) {
      return summary;
    }
    std::vector<size_t> order(numFrames);
    for (size_t i = 0; i < numFrames; ++i) {
      order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
      return result.frames[a].rmseDb < result.frames[b].rmseDb;
    });
    auto atFraction = [&](double fraction) {
      size_t index = static_cast<size_t>(fraction * static_cast<double>(numFrames - 1) + 0.5);
      return result.frames[order[index]].rmseDb;
    };
    summary.medianDb = atFraction(0.5);
    summary.percentile95Db = atFraction(0.95);
    const FramePerceptualError& worst = result.frames[order.back()];
    summary.worstDb = worst.rmseDb;
    summary.worstFrameIndex = worst.frameIndex;
    summary.worstFrameSeconds = result.sampleRate > 0 ?
      static_cast<double>(worst.startSample) / static_cast<double>(result.sampleRate) : 0.0;
    return summary;
  }

  bool perceptuallyCompareWavFiles(
      const std::string& losslessSourceFilename, const std::string& lossyEncodedFilename,
      const PerceptualComparisonOptions& options,
      Psychoacoustics::PsychoacousticModelType modelType,
      const Psychoacoustics::LoudnessCalibration& calibration,
      PerceptualComparisonResult& result) {
    // Read WAV files and verify their formats match
    WavFilePcmData sourceAudio, encodedAudio;
    if (!readWavFile(losslessSourceFilename, sourceAudio)) {
      LogError(kLogCategory, "Unable to read target (lossless) file: %s", losslessSourceFilename.c_str());
      return false;
    }
    if (!readWavFile(lossyEncodedFilename, encodedAudio)) {
      LogError(kLogCategory, "Unable to read encoded (lossy) file: %s", lossyEncodedFilename.c_str());
      return false;
    }
    if (sourceAudio.info.numChannels != encodedAudio.info.numChannels) {
      LogError(kLogCategory, "Files have different channel counts (%d vs %d)",
        sourceAudio.info.numChannels, encodedAudio.info.numChannels);
      return false;
    }
    if (sourceAudio.info.samplesPerSecond != encodedAudio.info.samplesPerSecond) {
      LogError(kLogCategory, "Files have different sample rates (%d vs %d)",
        sourceAudio.info.samplesPerSecond, encodedAudio.info.samplesPerSecond);
      return false;
    }

    const uint32_t sampleRate = sourceAudio.info.samplesPerSecond;
    auto model = createComparisonModel(modelType, calibration, sampleRate, options);
    return perceptuallyCompareAudio(sourceAudio.channels, encodedAudio.channels,
      sampleRate, options, *model, result);
  }

  void logComparisonSummary(const PerceptualComparisonResult& result, const char* logCategory) {
    if (result.frames.empty()) {
      LogInfo(logCategory, "No analysis frames to summarize");
      return;
    }
    const ComparisonSummary summary = summarizeComparison(result);
    LogInfo(logCategory, "Analyzed %d frames over %d samples (%.2f seconds)",
      (int)result.frames.size(), (int)result.numSamplesAnalyzed,
      result.sampleRate > 0 ? static_cast<double>(result.numSamplesAnalyzed) / result.sampleRate : 0.0);
    if (result.encodedDelaySamples != 0 || result.isEncodedInverted) {
      LogInfo(logCategory, "Compensated for an encoded delay of %d samples%s",
        result.encodedDelaySamples, result.isEncodedInverted ? " (polarity inverted)" : "");
    }
    LogInfo(logCategory, "Perceptual error per frame: median %.2f dB, 95th percentile %.2f dB, worst %.2f dB (frame %d, t=%.3fs)",
      summary.medianDb, summary.percentile95Db, summary.worstDb, summary.worstFrameIndex, summary.worstFrameSeconds);
    if (result.flutterRegions.size() >= 2) {
      LogInfo(logCategory, "Flutter (level jumps between 11.6 ms moments): %.2f dB overall, %.2f dB below %.0f Hz",
        result.flutterDb, result.flutterRegions[0].flutterDb, result.flutterRegions[0].highHz);
    }
    LogInfo(logCategory, "PEAQ-style: total noise-to-mask %.2f dB, distorted frames %.1f%%, bandwidth %.2f kHz (source %.2f kHz)",
      result.totalNoiseToMaskDb, 100.0f * result.distortedFrameFraction,
      result.bandwidthHz / 1000.0f, result.referenceBandwidthHz / 1000.0f);
    LogInfo(logCategory, "Overall perceptual error (rMSE, %s model): %.2f dB",
      result.modelName.c_str(), result.overallRmseDb);
  }

  namespace {
    // @param decimalDigits Number of digits of fractional precision to write for each value
    void writeJsonFloatArray(FILE* file, const FloatArray& values, int decimalDigits) {
      fputc('[', file);
      for (size_t i = 0; i < values.size(); ++i) {
        if (i > 0) {
          fputc(',', file);
        }
        fprintf(file, "%.*f", decimalDigits, values[i]);
      }
      fputc(']', file);
    }
  }

  bool writeComparisonResultJson(const PerceptualComparisonResult& result, const std::string& filename) {
    FILE* file = fopen(filename.c_str(), "w");
    if (!file) {
      LogError(kLogCategory, "Unable to open file for writing: %s", filename.c_str());
      return false;
    }

    // Structural keys/objects are indented for readability, but each frame's float arrays are
    // kept on a single line each (rather than one value per line) since a full comparison can
    // have tens of thousands of frames and pretty-printing every value would bloat the file size
    // by an order of magnitude for no readability benefit.
    fprintf(file, "{\n");
    fprintf(file, "  \"sampleRate\": %u,\n", result.sampleRate);
    fprintf(file, "  \"numChannels\": %u,\n", result.numChannels);
    fprintf(file, "  \"numSamplesAnalyzed\": %zu,\n", result.numSamplesAnalyzed);
    fprintf(file, "  \"fftSize\": %d,\n", result.options.fftSize);
    fprintf(file, "  \"hopSize\": %d,\n", result.hopSize);
    fprintf(file, "  \"overlapFraction\": %.4f,\n", result.options.overlapFraction);
    fprintf(file, "  \"referenceSplDb\": %.1f,\n", result.fullScaleDbSpl);
    fprintf(file, "  \"psychoacousticModel\": \"%s\",\n", result.modelName.c_str());
    fprintf(file, "  \"overallRmseDb\": %.1f,\n", result.overallRmseDb);

    fprintf(file, "  \"frequenciesHz\": ");
    writeJsonFloatArray(file, result.frequenciesHz, 3);
    fprintf(file, ",\n");

    fprintf(file, "  \"thresholdDbSpl\": ");
    writeJsonFloatArray(file, result.thresholdDbSpl, 1);
    fprintf(file, ",\n");

    fprintf(file, "  \"frames\": [\n");
    for (size_t i = 0; i < result.frames.size(); ++i) {
      const FramePerceptualError& frame = result.frames[i];
      double timeSeconds = result.sampleRate > 0 ?
        static_cast<double>(frame.startSample) / static_cast<double>(result.sampleRate) : 0.0;
      fprintf(file, "    {\n");
      fprintf(file, "      \"frameIndex\": %d,\n", frame.frameIndex);
      fprintf(file, "      \"startSample\": %zu,\n", frame.startSample);
      fprintf(file, "      \"timeSeconds\": %.5f,\n", timeSeconds);
      fprintf(file, "      \"rmseDb\": %.1f,\n", frame.rmseDb);
      fprintf(file, "      \"sourceDbSpl\": ");
      writeJsonFloatArray(file, frame.sourceDbSpl, 1);
      fprintf(file, ",\n      \"encodedDbSpl\": ");
      writeJsonFloatArray(file, frame.encodedDbSpl, 1);
      fprintf(file, ",\n      \"thresholdDbSpl\": ");
      writeJsonFloatArray(file, frame.thresholdDbSpl, 1);
      fprintf(file, ",\n      \"errorDb\": ");
      writeJsonFloatArray(file, frame.errorDb, 1);
      fprintf(file, "\n    }%s\n", (i + 1 < result.frames.size()) ? "," : "");
    }
    fprintf(file, "  ]\n");
    fprintf(file, "}\n");

    fclose(file);
    return true;
  }

  bool writeComparisonSummaryJson(const PerceptualComparisonResult& result, const std::string& filename) {
    FILE* file = fopen(filename.c_str(), "w");
    if (!file) {
      LogError(kLogCategory, "Unable to open file for writing: %s", filename.c_str());
      return false;
    }
    const ComparisonSummary summary = summarizeComparison(result);
    fprintf(file, "{\n");
    fprintf(file, "  \"psychoacousticModel\": \"%s\",\n", result.modelName.c_str());
    fprintf(file, "  \"referenceSplDb\": %.1f,\n", result.fullScaleDbSpl);
    fprintf(file, "  \"sampleRate\": %u,\n", result.sampleRate);
    fprintf(file, "  \"numChannels\": %u,\n", result.numChannels);
    fprintf(file, "  \"numSamplesAnalyzed\": %zu,\n", result.numSamplesAnalyzed);
    fprintf(file, "  \"encodedDelaySamples\": %d,\n", result.encodedDelaySamples);
    fprintf(file, "  \"isEncodedInverted\": %s,\n", result.isEncodedInverted ? "true" : "false");
    fprintf(file, "  \"fftSize\": %d,\n", result.options.fftSize);
    fprintf(file, "  \"hopSize\": %d,\n", result.hopSize);
    fprintf(file, "  \"overallRmseDb\": %.4f,\n", summary.overallRmseDb);
    fprintf(file, "  \"medianDb\": %.4f,\n", summary.medianDb);
    fprintf(file, "  \"percentile95Db\": %.4f,\n", summary.percentile95Db);
    fprintf(file, "  \"worstDb\": %.4f,\n", summary.worstDb);
    fprintf(file, "  \"worstFrameIndex\": %d,\n", summary.worstFrameIndex);
    fprintf(file, "  \"worstFrameSeconds\": %.5f,\n", summary.worstFrameSeconds);
    fprintf(file, "  \"totalNoiseToMaskDb\": %.4f,\n", result.totalNoiseToMaskDb);
    fprintf(file, "  \"distortedFrameFraction\": %.5f,\n", result.distortedFrameFraction);
    fprintf(file, "  \"referenceBandwidthHz\": %.1f,\n", result.referenceBandwidthHz);
    fprintf(file, "  \"bandwidthHz\": %.1f,\n", result.bandwidthHz);
    fprintf(file, "  \"flutterDb\": %.4f,\n", result.flutterDb);
    fprintf(file, "  \"flutterRegions\": [");
    for (size_t i = 0; i < result.flutterRegions.size(); ++i) {
      const auto& region = result.flutterRegions[i];
      fprintf(file, "%s{\"lowHz\": %.0f, \"highHz\": %.0f, \"flutterDb\": %.4f}",
        i > 0 ? ", " : "", region.lowHz, region.highHz, region.flutterDb);
    }
    fprintf(file, "],\n");
    // Every frame's start sample is firstFrameStartSample + index * hopSize
    fprintf(file, "  \"firstFrameStartSample\": %zu,\n", result.frames.empty() ? 0 : result.frames[0].startSample);
    // Per-frame arrays, so scripts can score any stretch (such as one clip of a mix)
    auto writeFrameValues = [&](const char* key, int decimalDigits, float FramePerceptualError::* field, bool isLast) {
      fprintf(file, "  \"%s\": [", key);
      for (size_t i = 0; i < result.frames.size(); ++i) {
        fprintf(file, "%s%.*f", i > 0 ? "," : "", decimalDigits, result.frames[i].*field);
      }
      fprintf(file, "]%s\n", isLast ? "" : ",");
    };
    writeFrameValues("frameRmseDb", 3, &FramePerceptualError::rmseDb, false);
    writeFrameValues("frameNoiseToMaskDb", 2, &FramePerceptualError::noiseToMaskDb, false);
    writeFrameValues("frameDistortedFraction", 1, &FramePerceptualError::distortedFraction, false);
    writeFrameValues("frameReferenceBandwidthHz", 0, &FramePerceptualError::referenceBandwidthHz, false);
    writeFrameValues("frameBandwidthHz", 0, &FramePerceptualError::bandwidthHz, true);
    fprintf(file, "}\n");
    fclose(file);
    return true;
  }
}
