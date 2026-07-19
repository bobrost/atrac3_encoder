#include "Psychoacoustics.h"
#include "util/MathUtil.h"
#include <cmath>

namespace Psychoacoustics {

  float calculatePerceptualErrorDb(float targetGainDbSpl, float encodedGainDbSpl, float perceptualThresholdDbSpl) {
    float errDb = std::fabsf(targetGainDbSpl - encodedGainDbSpl);
    return std::max(0.0f, errDb - perceptualThresholdDbSpl);
  }

  void calculatePerceptualErrorDb(int numFrequencies,
    const float* targetGainsDbSpl,
    const float* encodedGainsDbSpl,
    const float* perceptualThresholdsDbSpl,
    float* outPerceptualErrorDb) {
    for (int i=0; i<numFrequencies; ++i) {
      outPerceptualErrorDb[i] = calculatePerceptualErrorDb(targetGainsDbSpl[i], encodedGainsDbSpl[i], perceptualThresholdsDbSpl[i]);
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

  FloatArray generateATHTableDbFS(int sampleRate, int fftSize, float referenceFullScaleDbSpl){
    // First get the thresholds in dB SPL
    FloatArray values = generateATHTableDbSpl(sampleRate, fftSize);
    // Subtract the full scale reference to convert from dB SPL to dBFS
    for (float& v : values) {
      v -= referenceFullScaleDbSpl;
    }
    return values;
  }
}
