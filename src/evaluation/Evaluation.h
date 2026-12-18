#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include "util/ArrayUtil.h"

namespace Evaluation {

  // Calculate the root mean squared (like rMSE relative to 0) for a range of values
  float getRootMeanSquared(const float* values, int startOffset, int numValues);



  // Options controlling how two WAV files are compared, see compareWavFiles()
  struct PerceptualComparisonOptions {
    // Size (in samples) of each FFT analysis frame
    int fftSize = 512;
    // Fraction of each frame that overlaps with the next, e.g. 0.5 = 50% overlap
    float overlapFraction = 0.5f;
    // The assumed loudness, in dB SPL, of a 0 dBFS (full-scale) signal. Used to convert the
    // FFT bin amplitudes (measured relative to full scale) into dB SPL, the same physical
    // units as the absolute threshold of hearing curve, so both source/encoded amplitudes and
    // the threshold can be compared and reasoned about directly (and stay positive for
    // typical listening levels, instead of the large negative dBFS values a purely digital
    // scale would produce). 96 dB SPL is a common assumption for calibrated 16-bit playback.
    float referenceSplDb = 96.0f;
    // If true, each FramePerceptualError also retains its per-bin source/encoded dB SPL
    // spectrums and per-bin error array (needed to write out full JSON detail via
    // writeComparisonResultJson). Costs significant memory for long files.
    bool storePerBinSpectrums = false;
  };

  // Result of analyzing a single overlapped analysis frame
  struct FramePerceptualError {
    int frameIndex = 0;
    // Offset, in samples, of the start of this frame within the (shorter) source audio
    size_t startSample = 0;
    // rMSE, in decibels, of the per-frequency-bin perceptual error for this frame
    // (averaged across channels). 0 means the frame error is entirely below the threshold of hearing.
    float rmseDb = 0.0f;

    // Per-bin data, only populated when PerceptualComparisonOptions::storePerBinSpectrums is true.
    // Each is sized (fftSize/2 + 1), averaged across channels, in dB SPL.
    FloatArray sourceDbSpl;
    FloatArray encodedDbSpl;
    FloatArray errorDb;
  };

  // Full result of comparing a lossless and lossy WAV file
  struct PerceptualComparisonResult {
    uint32_t sampleRate = 0;
    uint16_t numChannels = 0;
    // Number of samples actually analyzed (the shorter of the two files' lengths)
    size_t numSamplesAnalyzed = 0;
    PerceptualComparisonOptions options;
    // Number of samples between the start of consecutive analysis frames
    int hopSize = 0;
    // Center frequency, in Hz, of each FFT bin (size fftSize/2 + 1)
    FloatArray frequenciesHz;
    // Absolute threshold of hearing, in dB SPL, for each FFT bin (size fftSize/2 + 1)
    FloatArray thresholdDbSpl;
    std::vector<FramePerceptualError> frames;
    // rMSE, in decibels, of every frame's rmseDb across the whole comparison
    float overallRmseDb = 0.0f;
  };

  // Compare a lossless target WAV file against a lossy encoded WAV file, computing the
  // FFT-based perceptual error (in decibels, above the absolute threshold of hearing) for
  // successive overlapped analysis frames.
  //
  // Both files must be uncompressed PCM with the same sample rate and channel count. If the
  // two files have different lengths, a warning is logged and the shorter length is used.
  //
  // @param targetFilename Lossless (reference) WAV file
  // @param encodedFilename Lossy (encoded) WAV file to evaluate against the target
  // @param options Analysis frame size / overlap / calibration settings
  // @param result Populated with per-frame and overall perceptual error results
  // @return true on success, false if the files couldn't be read or are incompatible
  bool perceptuallyCompareWavFiles(
    const std::string& losslessSourceFilename,
    const std::string& lossyEncodedFilename,
    const PerceptualComparisonOptions& options,
    PerceptualComparisonResult& result);

  // Compare lossless source audio against lossy encoded audio already in memory. This is the
  // core of perceptuallyCompareWavFiles, usable without writing either signal to disk.
  // @param sourceChannels Lossless (reference) samples per channel, in the signed 16-bit range
  //   (+/-32768), as readWavFile produces
  // @param encodedChannels Lossy (encoded) samples per channel, same range and channel count
  // @param sampleRate Sample rate in Hz shared by both signals
  // @param options Analysis frame size / overlap / calibration settings
  // @param result Populated with per-frame and overall perceptual error results
  // @return true on success, false if the options or inputs are invalid or incompatible
  bool perceptuallyCompareAudio(
    const std::vector<FloatArray>& sourceChannels,
    const std::vector<FloatArray>& encodedChannels,
    uint32_t sampleRate,
    const PerceptualComparisonOptions& options,
    PerceptualComparisonResult& result);

  // Log a short summary of a comparison: the overall score, plus the median, 95th percentile
  // and worst analysis frames (with time), so problem areas are easy to find.
  void logComparisonSummary(const PerceptualComparisonResult& result, const char* logCategory);

  // Write a comparison result out as JSON, for inspection with an external tool (e.g.
  // tools/wav_compare_viewer.html). Requires the result to have been computed with
  // PerceptualComparisonOptions::storePerBinSpectrums = true, otherwise the per-frame
  // spectrum/error arrays will be written out empty.
  // @return true on success, false if the file couldn't be written
  bool writeComparisonResultJson(const PerceptualComparisonResult& result, const std::string& filename);
}
