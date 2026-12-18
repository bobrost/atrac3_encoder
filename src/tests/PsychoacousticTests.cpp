#include "TestRunner.h"
#include "psychoacoustics/AbsoluteMaskingModel.h"
#include "psychoacoustics/DynamicMaskingModel.h"
#include "util/ArrayUtil.h"
#include "util/MathUtil.h"
#include <cmath>
#include <string>

namespace {
  using namespace Psychoacoustics;

  constexpr int kSampleRate = 44100;

  // A model fed numSamples of the given signal on both channels, then ended
  std::unique_ptr<IPsychoacousticModel> runModel(PsychoacousticModelType type, const FloatArray& signal) {
    auto model = createPsychoacousticModel(type, ArrayPool::create(), LoudnessCalibration(),
      kSampleRate, FrequencyGrid::atrac3Spectrum(kSampleRate));
    for (size_t start = 0; start < signal.size(); start += 1000) {
      size_t n = std::min<size_t>(1000, signal.size() - start);
      model->processStereoInput(&signal[start], &signal[start], n);
    }
    model->processStreamEnd();
    return model;
  }

  FloatArray makeSine(float hz, float amplitude, int numSamples) {
    FloatArray signal(numSamples);
    for (int i = 0; i < numSamples; ++i) {
      signal[i] = amplitude * std::sin(kTwoPi * hz * static_cast<float>(i) / static_cast<float>(kSampleRate));
    }
    return signal;
  }

  TestResult testLoudnessCalibration() {
    LoudnessCalibration c;
    c.fullScaleDbSpl = 96.0f;
    c.fullScaleAmplitude = 32768.0f;
    if (!isClose(c.amplitudeToDbSpl(32768.0f), 96.0f, 1e-4f)) return "Full scale should be 96 dB SPL";
    if (!isClose(c.amplitudeToDbFS(3276.8f), -20.0f, 1e-4f)) return "A tenth of full scale should be -20 dBFS";
    if (!isClose(c.dbSplToAmplitude(76.0f), 3276.8f, 0.01f)) return "76 dB SPL should be a tenth of full scale";
    if (!isClose(c.intensityToDbSpl(3276.8f * 3276.8f), 76.0f, 1e-3f)) return "Intensity conversion mismatch";
    if (!isClose(c.dbSplToIntensity(76.0f), 3276.8f * 3276.8f, 1.0f)) return "Inverse intensity conversion mismatch";
    if (!isClose(c.amplitudeToDbFS(0.0f), -120.0f, 1e-4f)) return "Silence should floor at -120 dBFS";
    return true;
  }

  TestResult testBarkRoundTrip() {
    for (float hz : {50.0f, 500.0f, 1000.0f, 4000.0f, 15000.0f}) {
      if (!isClose(barkToHz(hzToBark(hz)), hz, 0.1f)) {
        return "Bark round trip failed at " + std::to_string(hz) + " Hz";
      }
    }
    return true;
  }

  TestResult testAbsoluteModelIsThresholdOfHearing() {
    auto model = runModel(PsychoacousticModelType::AbsoluteThreshold, makeSine(1000.0f, 10000.0f, 8192));
    FloatArrayPtr t = model->getThresholdsDbSpl(0, 0, 2048);
    const FrequencyGrid& grid = model->getFrequencyGrid();
    for (int k = 0; k < grid.count; ++k) {
      if (!isClose((*t)[k], getAbsoluteThresholdOfHearingDbSpl(grid.getHz(k)), 1e-4f)) {
        return "Threshold differs from the absolute threshold at bin " + std::to_string(k);
      }
    }
    return true;
  }

  TestResult testDynamicModelSilenceIsThresholdOfHearing() {
    auto model = runModel(PsychoacousticModelType::DynamicMasking, FloatArray(8192, 0.0f));
    FloatArrayPtr t = model->getThresholdsDbSpl(1, 2048, 4096);
    return isClose(*t, model->getAbsoluteThresholdsDbSpl(), 1e-4f);
  }

  TestResult testDynamicModelToneMasking() {
    // A 1 kHz tone at 76 dB SPL raises the threshold near 1 kHz well above the absolute
    // threshold, but stays below the tone, and doesn't reach far-away frequencies
    const float toneDbSpl = 76.0f;
    LoudnessCalibration calibration;
    auto model = runModel(PsychoacousticModelType::DynamicMasking,
      makeSine(1000.0f, calibration.dbSplToAmplitude(toneDbSpl), kSampleRate));
    FloatArrayPtr t = model->getThresholdsDbSpl(0, 20480, 22528);
    const FrequencyGrid& grid = model->getFrequencyGrid();
    const FloatArray& ath = model->getAbsoluteThresholdsDbSpl();
    const int toneBin = static_cast<int>(1000.0f / grid.spacingHz);
    const int farBin = static_cast<int>(5000.0f / grid.spacingHz);
    if ((*t)[toneBin] < ath[toneBin] + 30.0f) return "Tone should mask well above the absolute threshold";
    if ((*t)[toneBin] > toneDbSpl - 14.5f) return "Tone masking threshold should sit well below the tone";
    if (!isClose((*t)[farBin], ath[farBin], 0.5f)) return "Tone shouldn't mask 5 kHz";
    return true;
  }

  TestResult testDynamicModelReadiness() {
    auto model = createPsychoacousticModel(PsychoacousticModelType::DynamicMasking, ArrayPool::create(),
      LoudnessCalibration(), kSampleRate, FrequencyGrid::atrac3Spectrum(kSampleRate));
    FloatArray silence(4096, 0.0f);
    model->processStereoInput(silence.data(), silence.data(), silence.size());
    if (!model->isReadyThrough(2048)) return "Should be ready for the start of the input";
    if (model->isReadyThrough(4096)) return "Shouldn't be ready until half a window past the span";
    model->processStreamEnd();
    if (!model->isReadyThrough(1000000)) return "Should always be ready after the stream ends";
    return true;
  }
}

void addPsychoacousticTests(TestRunner& runner) {
  runner.add("Psychoacoustics: loudness calibration", testLoudnessCalibration);
  runner.add("Psychoacoustics: Bark round trip", testBarkRoundTrip);
  runner.add("Psychoacoustics: absolute model is the threshold of hearing", testAbsoluteModelIsThresholdOfHearing);
  runner.add("Psychoacoustics: dynamic model in silence is the threshold of hearing", testDynamicModelSilenceIsThresholdOfHearing);
  runner.add("Psychoacoustics: dynamic model tone masking", testDynamicModelToneMasking);
  runner.add("Psychoacoustics: dynamic model readiness", testDynamicModelReadiness);
}
