#include "TestRunner.h"
#include "evaluation/Evaluation.h"
#include "util/MathUtil.h"
#include <cmath>
#include <random>
#include <string>

namespace {
  using namespace Psychoacoustics;

  constexpr int kSampleRate = 44100;

  // Music-like test signal: noise at about 70 dB SPL, with the full spectrum up to Nyquist
  FloatArray makeNoise(int numSamples, float amplitude, unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<float> normal(0.0f, amplitude);
    FloatArray signal(numSamples);
    for (float& s : signal) s = normal(random);
    return signal;
  }

  // Compare source with encoded (both used for both channels) using the PEAQ-style model
  bool compare(const FloatArray& source, const FloatArray& encoded, Evaluation::PerceptualComparisonResult& result) {
    Evaluation::PerceptualComparisonOptions options;
    LoudnessCalibration calibration;
    auto model = Evaluation::createComparisonModel(PsychoacousticModelType::PeaqMasking, calibration, kSampleRate, options);
    return Evaluation::perceptuallyCompareAudio({source, source}, {encoded, encoded}, kSampleRate, options, *model, result);
  }

  TestResult testIdenticalAudioHasNoNoise() {
    const FloatArray source = makeNoise(kSampleRate, 1000.0f, 1);
    Evaluation::PerceptualComparisonResult result;
    if (!compare(source, source, result)) return "Comparison failed";
    if (result.distortedFrameFraction != 0.0f) return "Identical audio shouldn't have distorted frames";
    if (result.totalNoiseToMaskDb > -60.0f) return "Identical audio should have no noise";
    if (std::fabs(result.bandwidthHz - result.referenceBandwidthHz) > 1.0f) return "Identical audio should keep its bandwidth";
    return true;
  }

  TestResult testLoudNoiseIsDistorted() {
    // Added noise as loud as the signal is plainly audible in every frame. (PEAQ measures noise
    // as the difference of the magnitude spectra, which hides part of uncorrelated noise: noise
    // 6 dB down only just reaches the mask)
    const FloatArray source = makeNoise(kSampleRate, 1000.0f, 1);
    const FloatArray noise = makeNoise(kSampleRate, 1000.0f, 2);
    FloatArray encoded(source.size());
    for (size_t i = 0; i < source.size(); ++i) encoded[i] = source[i] + noise[i];
    Evaluation::PerceptualComparisonResult result;
    if (!compare(source, encoded, result)) return "Comparison failed";
    if (result.distortedFrameFraction < 0.95f) {
      return "Loud noise should distort nearly every frame, got " + std::to_string(result.distortedFrameFraction);
    }
    if (result.totalNoiseToMaskDb < 0.0f) return "Loud noise should be above the mask on average";
    return true;
  }

  TestResult testLowpassLosesBandwidth() {
    // Tones at 1, 4, 10 and 14 kHz, at 60 dB SPL; the encoded audio drops the 14 kHz tone, so its
    // bandwidth should fall from about 14 kHz to about 10 kHz
    LoudnessCalibration calibration;
    const float amplitude = calibration.dbSplToAmplitude(60.0f);
    FloatArray source(kSampleRate, 0.0f), encoded(kSampleRate, 0.0f);
    for (float hz : {1000.0f, 4000.0f, 10000.0f, 14000.0f}) {
      for (int i = 0; i < kSampleRate; ++i) {
        const float s = amplitude * std::sin(kTwoPi * hz * static_cast<float>(i) / static_cast<float>(kSampleRate));
        source[i] += s;
        if (hz < 12000.0f) encoded[i] += s;
      }
    }
    Evaluation::PerceptualComparisonResult result;
    if (!compare(source, encoded, result)) return "Comparison failed";
    if (std::fabs(result.referenceBandwidthHz - 14000.0f) > 200.0f) {
      return "Source bandwidth should be about 14 kHz, got " + std::to_string(result.referenceBandwidthHz);
    }
    if (std::fabs(result.bandwidthHz - 10000.0f) > 200.0f) {
      return "Encoded bandwidth should be about 10 kHz, got " + std::to_string(result.bandwidthHz);
    }
    return true;
  }
}

void addEvaluationTests(TestRunner& runner) {
  runner.add("Evaluation: identical audio has no noise", testIdenticalAudioHasNoNoise);
  runner.add("Evaluation: loud noise is distorted", testLoudNoiseIsDistorted);
  runner.add("Evaluation: lowpass loses bandwidth", testLowpassLosesBandwidth);
}
