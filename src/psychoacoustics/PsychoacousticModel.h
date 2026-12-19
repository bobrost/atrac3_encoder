#pragma once

#include "psychoacoustics/Psychoacoustics.h"
#include "util/ArrayUtil.h"
#include <cstdint>
#include <memory>
#include <string>

namespace Psychoacoustics {

  // Evenly spaced frequencies at which a model reports thresholds
  struct FrequencyGrid {
    // Frequency of the first point, in Hz
    float firstHz = 0.0f;
    // Spacing between points, in Hz (each point represents a bin this wide)
    float spacingHz = 1.0f;
    // Number of points
    int count = 0;

    float getHz(int index) const { return firstHz + spacingHz * static_cast<float>(index); }

    // The ATRAC3 spectrum: 1024 bins evenly covering 0 Hz to Nyquist, bin k centered on
    // (k + 0.5) * nyquist / 1024
    static FrequencyGrid atrac3Spectrum(int sampleRate);
    // The bins of a real-signal FFT: fftSize / 2 + 1 points, bin k at k * sampleRate / fftSize
    static FrequencyGrid fftBins(int sampleRate, int fftSize);
  };

  // Which model to use for perceptual thresholds
  enum class PsychoacousticModelType {
    // Only the absolute threshold of hearing (AbsoluteMaskingModel)
    AbsoluteThreshold,
    // The absolute threshold plus simultaneous masking by the signal (DynamicMaskingModel)
    DynamicMasking,
    // PEAQ's FFT ear model mask (PeaqMaskingModel): an independent model for evaluation
    PeaqMasking,
  };

  // Command-line name of a model type ("ath", "masking" or "peaq")
  const char* getModelTypeName(PsychoacousticModelType type);
  // Parse a command-line model type name ("ath", "masking" or "peaq")
  // @return false if the name isn't recognized
  bool parseModelTypeName(const std::string& name, PsychoacousticModelType& outType);

  // A source of perceptual thresholds over time: for each channel and moment of the input, the
  // loudest a noise (such as coding error) can be at each frequency while staying inaudible.
  //
  // Models stream: feed the input audio in order with processStereoInput, then processStreamEnd.
  // Thresholds for a span of input are available once isReadyThrough(span end) is true, until
  // discardBefore releases them. Thresholds are in dB SPL, on the frequency grid given to the
  // constructor, and returned in buffers from the given array pool.
  class IPsychoacousticModel {
  public:
    static constexpr int kNumChannels = 2;

    virtual ~IPsychoacousticModel() = default;

    // Short description for logging
    virtual const char* getName() const = 0;

    // Append stereo input samples (in the calibration's amplitude units) and analyze what's possible
    // @param numSamples Number of samples per channel
    virtual void processStereoInput(const float* left, const float* right, size_t numSamples) = 0;

    // Mark the end of the input. After this, isReadyThrough is always true
    virtual void processStreamEnd() = 0;

    // Whether thresholds are available for any span ending at or before endSample
    // @param endSample Absolute input sample index (exclusive)
    virtual bool isReadyThrough(int64_t endSample) const = 0;

    // Thresholds for a span of input samples, combined conservatively (the quietest moment in
    // the span decides each frequency's threshold)
    // @param channel Channel index (0 = left, 1 = right)
    // @param startSample Absolute input sample index where the span starts
    // @param endSample Absolute input sample index where the span ends (exclusive)
    // @return Thresholds in dB SPL, one per point of the frequency grid, from the array pool
    virtual FloatArrayPtr getThresholdsDbSpl(int channel, int64_t startSample, int64_t endSample) const = 0;

    // Release analysis that only applies before the given sample, returning buffers to the pool
    virtual void discardBefore(int channel, int64_t sample) = 0;

    const LoudnessCalibration& getCalibration() const { return _calibration; }
    const FrequencyGrid& getFrequencyGrid() const { return _frequencyGrid; }
    int getSampleRate() const { return _sampleRate; }
    // The absolute threshold of hearing, in dB SPL, at each point of the frequency grid
    const FloatArray& getAbsoluteThresholdsDbSpl() const { return _absoluteThresholdsDbSpl; }

  protected:
    // @param arrayPool Pool for threshold buffers (the shared default pool if null)
    // @param calibration Converts the input amplitudes to physical loudness
    // @param sampleRate Input sample rate, in Hz
    // @param frequencyGrid Frequencies at which to report thresholds
    IPsychoacousticModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid);

    // A pooled copy of the absolute threshold of hearing
    FloatArrayPtr copyAbsoluteThresholds() const;

    std::shared_ptr<ArrayPool> _arrayPool;
    LoudnessCalibration _calibration;
    int _sampleRate;
    FrequencyGrid _frequencyGrid;
    FloatArray _absoluteThresholdsDbSpl;
  };

  struct DynamicMaskingModelOptions;

  // Create a model of the given type
  // @param arrayPool Pool for threshold buffers (the shared default pool if null)
  // @param calibration Converts the input amplitudes to physical loudness
  // @param sampleRate Input sample rate, in Hz
  // @param frequencyGrid Frequencies at which to report thresholds
  // @param maskingOptions Settings for the dynamic masking model (null for the defaults)
  std::unique_ptr<IPsychoacousticModel> createPsychoacousticModel(
    PsychoacousticModelType type,
    std::shared_ptr<ArrayPool> arrayPool,
    const LoudnessCalibration& calibration,
    int sampleRate,
    const FrequencyGrid& frequencyGrid,
    const DynamicMaskingModelOptions* maskingOptions = nullptr);

} // namespace
