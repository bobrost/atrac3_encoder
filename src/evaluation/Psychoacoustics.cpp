#include "Psychoacoustics.h"
#include "util/MathUtil.h"
#include <cmath>

namespace Psychoacoustics {

  float perceptualErrorAboveThresholdDb(float errorSignalDbSpl, float perceptualThresholdDbSpl) {
    return std::max(0.0f, errorSignalDbSpl - perceptualThresholdDbSpl);
  }

  void perceptualErrorAboveThresholdDb(int numFrequencies,
    const float* errorSignalsDbSpl,
    const float* perceptualThresholdsDbSpl,
    float* outPerceptualErrorDb) {
    for (int i=0; i<numFrequencies; ++i) {
      outPerceptualErrorDb[i] = perceptualErrorAboveThresholdDb(errorSignalsDbSpl[i], perceptualThresholdsDbSpl[i]);
    }
  }

  float signalToMaskRatioDb(float signalLevelDbSpl, float maskingThresholdDbSpl) {
    return signalLevelDbSpl - maskingThresholdDbSpl;
  }

  void signalToMaskRatioDb(int numFrequencies,
    const float* signalLevelsDbSpl,
    const float* maskingThresholdsDbSpl,
    float* outSignalToMaskRatioDb) {
    for (int i=0; i<numFrequencies; ++i) {
      outSignalToMaskRatioDb[i] = signalToMaskRatioDb(signalLevelsDbSpl[i], maskingThresholdsDbSpl[i]);
    }
  }

  float getAbsoluteThresholdOfHearingDbSpl(float frequencyHz) {
    // Terhardt et al. absolute threshold of hearing approximation, in dB SPL.
    // The formula is only meaningful over the audible range; clamp its input so
    // frequencies at/beyond the edges of human hearing flatten out to the edge
    // value instead of diverging (e.g. towards +inf as frequencyHz approaches 0).
    constexpr float kMinFrequencyHz = 20.0f;
    constexpr float kMaxFrequencyHz = 20000.0f;
    float clampedHz = clamp(frequencyHz, kMinFrequencyHz, kMaxFrequencyHz);

    // f is in kHz for this formula.
    float f = clampedHz / 1000.0f;
    return 3.64f * std::pow(f, -0.8f)
      - 6.5f * std::exp(-0.6f * (f - 3.3f) * (f - 3.3f))
      + 1e-3f * (f * f * f * f);
  }

  FloatArray generateFftFrequencyLookupTable(int sampleRate, int fftSize) {
    int numBins = fftSize / 2 + 1;
    FloatArray resultCenterHz(numBins);
    float binWidthHz = static_cast<float>(sampleRate) / static_cast<float>(fftSize);
    for (int i = 0; i < numBins; ++i) {
      resultCenterHz[i] = static_cast<float>(i) * binWidthHz;
    }
    return resultCenterHz;
  }

  FloatArray generateATHTableDbSpl(int sampleRate, int fftSize) {
    // First get the array as Hz per bin
    FloatArray values = generateFftFrequencyLookupTable(sampleRate, fftSize);
    // Convert from Hz to dB SPL
    for (float& v : values) {
      v = getAbsoluteThresholdOfHearingDbSpl(v);
    }
    return values;
  }
}
