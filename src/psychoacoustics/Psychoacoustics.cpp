#include "psychoacoustics/Psychoacoustics.h"
#include "util/MathUtil.h"
#include <algorithm>
#include <cmath>

namespace Psychoacoustics {

  float LoudnessCalibration::amplitudeToDbFS(float amplitude) const {
    return gainToDecibels(std::max(std::fabs(amplitude) / fullScaleAmplitude, kMinFullScaleFraction));
  }

  float LoudnessCalibration::dbFSToAmplitude(float dbFS) const {
    return fullScaleAmplitude * decibelsToGain(dbFS);
  }

  float LoudnessCalibration::amplitudeToDbSpl(float amplitude) const {
    return amplitudeToDbFS(amplitude) + fullScaleDbSpl;
  }

  float LoudnessCalibration::dbSplToAmplitude(float dbSpl) const {
    return dbFSToAmplitude(dbSpl - fullScaleDbSpl);
  }

  float LoudnessCalibration::intensityToDbSpl(float intensity) const {
    const float fullScaleIntensity = fullScaleAmplitude * fullScaleAmplitude;
    const float minFraction = kMinFullScaleFraction * kMinFullScaleFraction;
    return powerRatioToDecibels(std::max(intensity / fullScaleIntensity, minFraction)) + fullScaleDbSpl;
  }

  float LoudnessCalibration::dbSplToIntensity(float dbSpl) const {
    return fullScaleAmplitude * fullScaleAmplitude * decibelsToPowerRatio(dbSpl - fullScaleDbSpl);
  }

  void LoudnessCalibration::dbSplToAmplitudes(const float* dbSpl, float* outAmplitudes, int numValues) const {
    for (int i = 0; i < numValues; ++i) {
      outAmplitudes[i] = dbSplToAmplitude(dbSpl[i]);
    }
  }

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

  float hzToBark(float frequencyHz) {
    float f = std::max(0.0f, frequencyHz);
    float f7500 = f / 7500.0f;
    return 13.0f * std::atan(0.00076f * f) + 3.5f * std::atan(f7500 * f7500);
  }

  float barkToHz(float bark) {
    // hzToBark increases monotonically, so bisect
    float lo = 0.0f, hi = 100000.0f;
    for (int i = 0; i < 40; ++i) {
      float mid = 0.5f * (lo + hi);
      if (hzToBark(mid) < bark) {
        lo = mid;
      } else {
        hi = mid;
      }
    }
    return 0.5f * (lo + hi);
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
