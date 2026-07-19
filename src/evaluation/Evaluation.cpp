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
    constexpr float kFullScaleAmplitude = 32768.0f;
    constexpr float kMinAmplitudeFloor = 1e-6f;

    // Periodic Hann window (sums to fftSize/2 gain for a coherent tone, used to normalize FFT bins
    // back to their approximate input amplitude)
    FloatArray makeHannWindow(int n) {
      FloatArray window(n);
      for (int i = 0; i < n; ++i) {
        window[i] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(n)));
      }
      return window;
    }

    // Compute per-bin amplitude in dBFS for one windowed frame of samples, via FFT.
    // @param samples Source channel samples (full length, not just this frame)
    // @param frameStart Offset into samples where this analysis frame begins
    // @param window Analysis window, its size determines the FFT size
    // @param windowGain Normalization factor (sum of window coefficients / 2) for a coherent tone
    // @param outDb Result buffer of size (window.size()/2 + 1), amplitude in dBFS per bin
    void computeFrameSpectrumDbFS(
        const FloatArray& samples, size_t frameStart,
        const FloatArray& window, float windowGain,
        FloatArray& outDbFS) {
      // Keep static arrays for reuse
      static FloatArray real;
      static FloatArray imag;

      // Initialize the arrays (real = windowed signal, imag = 0) and perform FFT
      int fftSize = static_cast<int>(window.size());
      real.resize(fftSize);
      imag.assign(fftSize, 0.0f);
      for (int i = 0; i < fftSize; ++i) {
        real[i] = samples[frameStart + i] * window[i];
      }
      FFT::forwardFFT(real.data(), imag.data(), fftSize);

      // Convert FFT values to dBFS
      int numBins = fftSize / 2 + 1;
      outDbFS.resize(numBins);
      for (int i = 0; i < numBins; ++i) {
        float magnitude = calculateMagnitude(real[i], imag[i]) / windowGain;
        float amplitudeFraction = std::max(magnitude / kFullScaleAmplitude, kMinAmplitudeFloor);
        outDbFS[i] = gainToDecibels(amplitudeFraction);
      }
    }
  }





  bool perceptuallyCompareWavFiles(
      const std::string& losslessSourceFilename, const std::string& lossyEncodedFilename,
      const PerceptualComparisonOptions& options,
      PerceptualComparisonResult& result) {
    result = PerceptualComparisonResult();
    result.options = options;

    // Verify options are valid
    if (options.fftSize <= 0 || (options.fftSize % 2) != 0) {
      LogError(kLogCategory, "fftSize must be a positive even number (got %d)", options.fftSize);
      return false;
    }
    if (options.overlapFraction < 0.0f || options.overlapFraction >= 1.0f) {
      LogError(kLogCategory, "overlapFraction must be in [0, 1) (got %f)", options.overlapFraction);
      return false;
    }

    // Read WAV files and verify they are valid and compatible for comparison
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

    size_t numChannels = sourceAudio.channels.size();
    size_t sourceNumSamples = numChannels > 0 ? sourceAudio.channels[0].size() : 0;
    size_t encodedNumSamples = numChannels > 0 ? encodedAudio.channels[0].size() : 0;
    size_t numSamples = std::min(sourceNumSamples, encodedNumSamples);
    if (sourceNumSamples != encodedNumSamples) {
      LogWarning(kLogCategory,
        "Files have different lengths (%d vs %d samples), comparing the first %d samples",
        (int)sourceNumSamples, (int)encodedNumSamples, (int)numSamples);
    }

    result.sampleRate = sourceAudio.info.samplesPerSecond;
    result.numChannels = sourceAudio.info.numChannels;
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

    FloatArray athDbFS = Psychoacoustics::generateATHTableDbFS(
      result.sampleRate, fftSize, options.referenceSplDb);

    result.hopSize = hopSize;
    result.frequenciesHz = Psychoacoustics::generateFftFrequencyLookupTable(result.sampleRate, fftSize);
    result.thresholdDbFS = athDbFS;

    // Allocate and calculate the spectrums in dBFS, and error in dB
    FloatArray sourceDbFS, encodedDbFS, perBinErrorDb(numBins), frameErrorDb(numBins);
    FloatArray frameSourceDbFS(numBins), frameEncodedDbFS(numBins);
    int frameIndex = 0;
    float channelScale = 1.0f / static_cast<float>(numChannels); // average error if stereo channels
    for (size_t frameStart = 0; frameStart + fftSize <= numSamples; frameStart += hopSize, ++frameIndex) {
      std::fill(frameErrorDb.begin(), frameErrorDb.end(), 0.0f);
      std::fill(frameSourceDbFS.begin(), frameSourceDbFS.end(), 0.0f);
      std::fill(frameEncodedDbFS.begin(), frameEncodedDbFS.end(), 0.0f);
      for (size_t ch = 0; ch < numChannels; ++ch) {
        computeFrameSpectrumDbFS(sourceAudio.channels[ch], frameStart, window, windowGain, sourceDbFS);
        computeFrameSpectrumDbFS(encodedAudio.channels[ch], frameStart, window, windowGain, encodedDbFS);
        Psychoacoustics::calculatePerceptualErrorDb(
          numBins,
          sourceDbFS.data(), encodedDbFS.data(),
          athDbFS.data(), perBinErrorDb.data());
        for (int i = 0; i < numBins; ++i) {
          frameErrorDb[i] += perBinErrorDb[i] * channelScale;
          frameSourceDbFS[i] += sourceDbFS[i] * channelScale;
          frameEncodedDbFS[i] += encodedDbFS[i] * channelScale;
        }
      }

      // Return result
      FramePerceptualError frameResult;
      frameResult.frameIndex = frameIndex;
      frameResult.startSample = frameStart;
      frameResult.rmseDb = getRootMeanSquared(frameErrorDb.data(), 0, numBins);
      if (options.storePerBinSpectrums) {
        frameResult.sourceDbFS = frameSourceDbFS;
        frameResult.encodedDbFS = frameEncodedDbFS;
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

    fprintf(file, "  \"thresholdDbFS\": ");
    writeJsonFloatArray(file, result.thresholdDbFS, 1);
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
      fprintf(file, "      \"sourceDbFS\": ");
      writeJsonFloatArray(file, frame.sourceDbFS, 1);
      fprintf(file, ",\n      \"encodedDbFS\": ");
      writeJsonFloatArray(file, frame.encodedDbFS, 1);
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
