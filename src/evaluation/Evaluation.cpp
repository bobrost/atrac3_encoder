#include <cmath>
#include <algorithm>
#include <cstdio>
#include "Evaluation.h"
#include "Psychoacoustics.h"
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
    // Full-scale amplitude of a 16-bit PCM sample, used as the 0 dBFS reference
    constexpr float kFullScale16BitSampleAmplitude = 32768.0f;
    // Floor applied to amplitude fractions before taking a log, expressed as a fraction of full
    // scale (1e-6 of full scale is -120 dBFS), so a silent bin doesn't produce -infinity dB
    constexpr float kMinFullScaleAmplitudeFraction = 1e-6f;
    // Floor applied to a linear-domain magnitude difference before taking a log, so two nearly
    // (or exactly) identical magnitudes don't produce -infinity dB
    constexpr float kMinLinearMagnitudeDifference = 1e-6f;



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

    // Convert one complex FFT bin (in raw, windowed digital-sample-amplitude units, i.e. the
    // output of computeWindowedFftBins) into that bin's magnitude, expressed as a physical
    // loudness in dB SPL. Used for both the source and encoded spectrums; see
    // dbSplMagnitudeDifferenceToDbSpl below for how their magnitudes are then compared.
    // @param realSampleAmplitude Real component of the FFT bin, digital-sample-amplitude units
    // @param imagSampleAmplitude Imaginary component of the FFT bin, digital-sample-amplitude units
    // @param windowGain Normalization factor (sum of window coefficients / 2) for a coherent tone
    // @param referenceSplDb The assumed dB SPL loudness of a 0 dBFS (full-scale) signal, used to
    //   convert the FFT's digital-full-scale amplitude into physical dB SPL units
    // @return The bin's loudness in dB SPL
    float fftBinToDbSpl(float realSampleAmplitude, float imagSampleAmplitude, float windowGain, float referenceSplDb) {
      float magnitudeSampleAmplitude = calculateMagnitude(realSampleAmplitude, imagSampleAmplitude) / windowGain;
      float fullScaleAmplitudeFraction = std::max(
        magnitudeSampleAmplitude / kFullScale16BitSampleAmplitude, kMinFullScaleAmplitudeFraction);
      return gainToDecibels(fullScaleAmplitudeFraction) + referenceSplDb;
    }

    // Array form of fftBinToDbSpl: converts an entire complex FFT spectrum (as produced by
    // computeWindowedFftBins) to dB SPL, one bin at a time.
    // @param realSampleAmplitude Real components of the FFT bins, digital-sample-amplitude units
    // @param imagSampleAmplitude Imaginary components of the FFT bins, digital-sample-amplitude units
    // @param numBins Number of bins to convert (starting at index 0 of the input arrays)
    // @param windowGain Normalization factor (sum of window coefficients / 2) for a coherent tone
    // @param referenceSplDb The assumed dB SPL loudness of a 0 dBFS (full-scale) signal
    // @param outDbSpl Result buffer of size numBins, loudness in dB SPL per bin
    void fftSpectrumToDbSpl(
        const FloatArray& realSampleAmplitude, const FloatArray& imagSampleAmplitude, int numBins,
        float windowGain, float referenceSplDb, FloatArray& outDbSpl) {
      outDbSpl.resize(numBins);
      for (int i = 0; i < numBins; ++i) {
        outDbSpl[i] = fftBinToDbSpl(realSampleAmplitude[i], imagSampleAmplitude[i], windowGain, referenceSplDb);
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
      float sourceLinearMagnitude = std::pow(10.0f, sourceMagnitudeDbSpl / 20.0f);
      float encodedLinearMagnitude = std::pow(10.0f, encodedMagnitudeDbSpl / 20.0f);
      float linearMagnitudeDifference = std::max(
        std::fabs(sourceLinearMagnitude - encodedLinearMagnitude), kMinLinearMagnitudeDifference);
      return 20.0f * std::log10(linearMagnitudeDifference);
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

    // @param amplitude A value nominally 0-1, already converted to the normalized range
    // @return A value in decibels, generally negative (quiet is closer to -120, loud is closer to 0)
    inline float amplitudeToDbFS(float amplitude) {
      // Floor applied to amplitude fractions before taking a log, expressed as a fraction of full
      // scale (1e-6 of full scale is -120 dBFS), so a silent bin doesn't produce -infinity dB
      constexpr float kMinFullScaleAmplitudeFraction = 1e-6f;
      amplitude = std::max(amplitude, kMinFullScaleAmplitudeFraction);
      return 20.0f * std::log10(std::abs(amplitude));
    }


    // Get the audible error in dB
    // Assumes the incoming signal is in normalized range (0-1 magnitude)
    float computeFftBinErrorDb(
      const float sourceReal, const float sourceImag,
      const float encodedReal, const float encodedImag,
      const float thresholdDbSpl, const float fullScaleDbSpl, bool shouldLog) {

      // get magnitude of the complex error vector
      //const float errMagnitude = calculateMagnitude(encodedReal - sourceReal, encodedImag - sourceImag);
      const float sourceMag = calculateMagnitude(sourceReal, sourceImag);
      const float encodedMag = calculateMagnitude(encodedReal, encodedImag);
      const float errMag = std::abs(sourceMag - encodedMag);

      //const float sourceDbSpl = amplitudeToDbSpl(sourceMag, kFullScale16BitSampleAmplitude, fullScaleDbSpl);
      //const float encodedDbSpl = amplitudeToDbSpl(encodedMag, kFullScale16BitSampleAmplitude, fullScaleDbSpl);
      const float sourceDbFS = amplitudeToDbFS(sourceMag);
      const float encodedDbFS = amplitudeToDbFS(encodedMag);
      const float errDbFS = amplitudeToDbFS(errMag);


      // convert linear amplitude to dBFS
      //const float errDbFS = 20.0f * std::log10f(std::max(errMag, kMinLinearMagnitudeDifference)); // negative value
      // offset to convert from dBFS to dB SPL
      const float errDbSpl = errDbFS + fullScaleDbSpl;
      const float audibleErrDb = std::max(0.0f, errDbSpl - thresholdDbSpl);

      if (shouldLog) {
        constexpr float scale = 32768.0f;
        LogInfo(kLogCategory, "source:  (%0.02f, %0.02f, mag %0.02f, %0.1f dB SPL)", sourceReal*scale, sourceImag*scale, sourceMag*scale, sourceDbFS + fullScaleDbSpl);
        LogInfo(kLogCategory, "encoded: (%0.02f, %0.02f, mag %0.02f, %0.1f dB SPL)", encodedReal*scale, encodedImag*scale, encodedMag*scale, encodedDbFS + fullScaleDbSpl);
        LogInfo(kLogCategory, "errMag %0.02f, errDbFS %0.01f, errDbSpl %0.01f, audibleErrDb %0.01f", errMag*scale, errDbFS, errDbSpl, audibleErrDb);

        //LogInfo(kLogCategory, "source:  (%0.02f, %0.02f, mag %0.02f, %0.1f dB SPL)", sourceReal, sourceImag, sourceMag, sourceDbFS + fullScaleDbSpl);
        //LogInfo(kLogCategory, "encoded: (%0.02f, %0.02f, mag %0.02f, %0.1f dB SPL)", encodedReal, encodedImag, encodedMag, encodedDbFS + fullScaleDbSpl);
        //LogInfo(kLogCategory, "errMag %0.02f, errDbFS %0.01f, errDbSpl %0.01f", errMag, errDbFS, errDbSpl);
      }
      return audibleErrDb;
    }


    void computeFftBinErrorsDb(
        const FloatArray& sourceReal, const FloatArray& sourceImag,
        const FloatArray& encodedReal, const FloatArray& encodedImag,
        const FloatArray& thresholdDbSpl, float fullScaleDbSpl,
        int numBins, float gainScale,
        FloatArray& outErrorDb, bool shouldLog) {
      outErrorDb.resize(numBins);
      for (int i=0; i<numBins; ++i) {
        outErrorDb[i] = computeFftBinErrorDb(
          sourceReal[i] * gainScale, sourceImag[i] * gainScale,
          encodedReal[i] * gainScale, encodedImag[i] * gainScale,
          thresholdDbSpl[i], fullScaleDbSpl, shouldLog && i==5);
      }
    }

  }





  bool perceptuallyCompareAudio(
      const std::vector<FloatArray>& sourceChannels,
      const std::vector<FloatArray>& encodedChannels,
      uint32_t sampleRate,
      const PerceptualComparisonOptions& options,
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
    if (sourceChannels.size() != encodedChannels.size()) {
      LogError(kLogCategory, "Audio has different channel counts (%d vs %d)",
        (int)sourceChannels.size(), (int)encodedChannels.size());
      return false;
    }
    if (sampleRate == 0) {
      LogError(kLogCategory, "Sample rate must be positive");
      return false;
    }

    size_t numChannels = sourceChannels.size();
    size_t sourceNumSamples = sourceChannels[0].size();
    size_t encodedNumSamples = encodedChannels[0].size();
    for (size_t ch = 1; ch < numChannels; ++ch) {
      sourceNumSamples = std::min(sourceNumSamples, sourceChannels[ch].size());
      encodedNumSamples = std::min(encodedNumSamples, encodedChannels[ch].size());
    }
    size_t numSamples = std::min(sourceNumSamples, encodedNumSamples);
    if (sourceNumSamples != encodedNumSamples) {
      LogWarning(kLogCategory,
        "Source and encoded audio have different lengths (%d vs %d samples), comparing the first %d samples",
        (int)sourceNumSamples, (int)encodedNumSamples, (int)numSamples);
    }

    result.sampleRate = sampleRate;
    result.numChannels = static_cast<uint32_t>(numChannels);
    result.numSamplesAnalyzed = numSamples;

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

    FloatArray athDbSpl = Psychoacoustics::generateATHTableDbSpl(result.sampleRate, fftSize);

    result.hopSize = hopSize;
    result.frequenciesHz = Psychoacoustics::generateFftFrequencyLookupTable(result.sampleRate, fftSize);
    result.thresholdDbSpl = athDbSpl;

    // Allocate and calculate the spectrums in dB SPL, and error in dB
    FloatArray sourceReal, sourceImag, encodedReal, encodedImag;
    FloatArray sourceDbSpl, encodedDbSpl, errorSignalDbSpl, perBinErrorDb(numBins), frameErrorDb(numBins);
    FloatArray frameSourceDbSpl(numBins), frameEncodedDbSpl(numBins);
    int frameIndex = 0;
    float channelScale = 1.0f / static_cast<float>(numChannels); // average error if stereo channels
    for (size_t frameStart = 0; frameStart + fftSize <= numSamples; frameStart += hopSize, ++frameIndex) {
      std::fill(frameErrorDb.begin(), frameErrorDb.end(), 0.0f);
      std::fill(frameSourceDbSpl.begin(), frameSourceDbSpl.end(), 0.0f);
      std::fill(frameEncodedDbSpl.begin(), frameEncodedDbSpl.end(), 0.0f);
      for (size_t ch = 0; ch < numChannels; ++ch) {
        computeWindowedFftBins(sourceChannels[ch], frameStart, window, sourceReal, sourceImag);
        computeWindowedFftBins(encodedChannels[ch], frameStart, window, encodedReal, encodedImag);

        // Loudness of the source and encoded signals themselves, in dB SPL (kept for display/JSON)
        fftSpectrumToDbSpl(sourceReal, sourceImag, numBins, windowGain, options.referenceSplDb, sourceDbSpl);
        fftSpectrumToDbSpl(encodedReal, encodedImag, numBins, windowGain, options.referenceSplDb, encodedDbSpl);


        /*
        // Loudness of the error signal, in dB SPL, from the magnitude difference (phase ignored)
        dbSplMagnitudeDifferenceToDbSpl(sourceDbSpl, encodedDbSpl, numBins, errorSignalDbSpl);
        Psychoacoustics::perceptualErrorAboveThresholdDb(
          numBins,
          errorSignalDbSpl.data(),
          athDbSpl.data(), perBinErrorDb.data());
        */
        const float sampleScale = 1.0f / (32768 * windowGain);
        const bool shouldLog = (ch==0 && frameIndex==910);
        computeFftBinErrorsDb(
          sourceReal, sourceImag, encodedReal, encodedImag,
          athDbSpl, options.referenceSplDb,
          numBins, sampleScale,
          perBinErrorDb, shouldLog);


        for (int i = 0; i < numBins; ++i) {
          frameErrorDb[i] += perBinErrorDb[i] * channelScale;
          frameSourceDbSpl[i] += sourceDbSpl[i] * channelScale;
          frameEncodedDbSpl[i] += encodedDbSpl[i] * channelScale;
        }
      }

      // Return result
      FramePerceptualError frameResult;
      frameResult.frameIndex = frameIndex;
      frameResult.startSample = frameStart;
      frameResult.rmseDb = getRootMeanSquared(frameErrorDb.data(), 0, numBins);
      if (options.storePerBinSpectrums) {
        frameResult.sourceDbSpl = frameSourceDbSpl;
        frameResult.encodedDbSpl = frameEncodedDbSpl;
        frameResult.errorDb = frameErrorDb;
      }
      result.frames.push_back(frameResult);
    }

    FloatArray allFrameRmseDb(result.frames.size());
    for (size_t i = 0; i < result.frames.size(); ++i) {
      allFrameRmseDb[i] = result.frames[i].rmseDb;
    }
    result.overallRmseDb = getRootMeanSquared(allFrameRmseDb.data(), 0, static_cast<int>(allFrameRmseDb.size()));

    return true;
  }

  bool perceptuallyCompareWavFiles(
      const std::string& losslessSourceFilename, const std::string& lossyEncodedFilename,
      const PerceptualComparisonOptions& options,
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

    return perceptuallyCompareAudio(sourceAudio.channels, encodedAudio.channels,
      sourceAudio.info.samplesPerSecond, options, result);
  }

  void logComparisonSummary(const PerceptualComparisonResult& result, const char* logCategory) {
    const size_t numFrames = result.frames.size();
    if (numFrames == 0) {
      LogInfo(logCategory, "No analysis frames to summarize");
      return;
    }
    std::vector<size_t> order(numFrames);
    for (size_t i = 0; i < numFrames; ++i) {
      order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
      return result.frames[a].rmseDb < result.frames[b].rmseDb;
    });
    auto frameAtFraction = [&](double fraction) -> const FramePerceptualError& {
      size_t index = static_cast<size_t>(fraction * static_cast<double>(numFrames - 1) + 0.5);
      return result.frames[order[index]];
    };
    auto seconds = [&](const FramePerceptualError& frame) {
      return result.sampleRate > 0 ?
        static_cast<double>(frame.startSample) / static_cast<double>(result.sampleRate) : 0.0;
    };
    const FramePerceptualError& median = frameAtFraction(0.5);
    const FramePerceptualError& p95 = frameAtFraction(0.95);
    const FramePerceptualError& worst = result.frames[order.back()];
    LogInfo(logCategory, "Analyzed %d frames over %d samples (%.2f seconds)",
      (int)numFrames, (int)result.numSamplesAnalyzed,
      result.sampleRate > 0 ? static_cast<double>(result.numSamplesAnalyzed) / result.sampleRate : 0.0);
    LogInfo(logCategory, "Perceptual error per frame: median %.2f dB, 95th percentile %.2f dB, worst %.2f dB (frame %d, t=%.3fs)",
      median.rmseDb, p95.rmseDb, worst.rmseDb, worst.frameIndex, seconds(worst));
    LogInfo(logCategory, "Overall perceptual error (rMSE): %.2f dB", result.overallRmseDb);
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
    fprintf(file, "  \"referenceSplDb\": %.1f,\n", result.options.referenceSplDb);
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
      fprintf(file, ",\n      \"errorDb\": ");
      writeJsonFloatArray(file, frame.errorDb, 1);
      fprintf(file, "\n    }%s\n", (i + 1 < result.frames.size()) ? "," : "");
    }
    fprintf(file, "  ]\n");
    fprintf(file, "}\n");

    fclose(file);
    return true;
  }
}
