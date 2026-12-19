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
  std::unique_ptr<IPsychoacousticModel> runModel(PsychoacousticModelType type, const FloatArray& signal,
      const DynamicMaskingModelOptions& options = DynamicMaskingModelOptions()) {
    auto model = createPsychoacousticModel(type, ArrayPool::create(), LoudnessCalibration(),
      kSampleRate, FrequencyGrid::atrac3Spectrum(kSampleRate), &options);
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

  TestResult testDynamicModelPostMasking() {
    // A 1 kHz tone at 76 dB SPL stops at 0.5 s. Its masking lingers, falling at the decay rate,
    // then returns to the absolute threshold; with post-masking off it vanishes at once
    LoudnessCalibration calibration;
    FloatArray signal = makeSine(1000.0f, calibration.dbSplToAmplitude(76.0f), kSampleRate);
    std::fill(signal.begin() + kSampleRate / 2, signal.end(), 0.0f);
    DynamicMaskingModelOptions withDecay;
    withDecay.postMaskingDecayDbPerMs = 0.3f;
    DynamicMaskingModelOptions noDecay = withDecay;
    noDecay.postMaskingDecayDbPerMs = 0.0f;
    auto decaying = runModel(PsychoacousticModelType::DynamicMasking, signal, withDecay);
    auto instant = runModel(PsychoacousticModelType::DynamicMasking, signal, noDecay);
    const int bin = static_cast<int>(1000.0f / decaying->getFrequencyGrid().spacingHz);
    const float ath = decaying->getAbsoluteThresholdsDbSpl()[bin];
    // Threshold over a short span (about one hop) starting the given time after the tone ends
    auto thresholdAfter = [&](IPsychoacousticModel& model, float ms) {
      const int64_t start = kSampleRate / 2 + static_cast<int64_t>(ms * kSampleRate / 1000.0f);
      return (*model.getThresholdsDbSpl(0, start, start + 441))[bin];
    };
    const float during = (*decaying->getThresholdsDbSpl(0, 11025, 11466))[bin];
    const float at40 = thresholdAfter(*decaying, 40.0f);
    const float at80 = thresholdAfter(*decaying, 80.0f);
    if (thresholdAfter(*instant, 40.0f) > ath + 0.5f) return "Without post-masking, masking should end with the tone";
    if (at40 < ath + 20.0f) return "Masking should linger 40 ms after the tone";
    if (at40 > during - 3.0f) return "Masking should have started falling 40 ms after the tone";
    // 40 ms at 0.3 dB/ms is 12 dB
    if (!isClose(at40 - at80, 12.0f, 1.5f)) return "Masking should fall at 0.3 dB/ms, fell " + std::to_string(at40 - at80) + " dB in 40 ms";
    if (!isClose(thresholdAfter(*decaying, 300.0f), ath, 0.5f)) return "Masking should be gone 300 ms after the tone";
    return true;
  }

  TestResult testDynamicModelBassMinimumSignalToMask() {
    // A loud 80 Hz tone spreads masking over a quiet 260 Hz tone. The minimum signal-to-mask
    // ratio keeps the quiet tone's threshold well below it, as it would be without the guard
    LoudnessCalibration calibration;
    FloatArray signal = makeSine(80.0f, calibration.dbSplToAmplitude(90.0f), kSampleRate);
    const FloatArray quiet = makeSine(260.0f, calibration.dbSplToAmplitude(55.0f), kSampleRate);
    for (size_t i = 0; i < signal.size(); ++i) signal[i] += quiet[i];
    DynamicMaskingModelOptions guarded;
    DynamicMaskingModelOptions unguarded;
    unguarded.minSignalToMaskDb = 0.0f;
    auto withGuard = runModel(PsychoacousticModelType::DynamicMasking, signal, guarded);
    auto withoutGuard = runModel(PsychoacousticModelType::DynamicMasking, signal, unguarded);
    const int bin = static_cast<int>(260.0f / withGuard->getFrequencyGrid().spacingHz);
    const float guardedDb = (*withGuard->getThresholdsDbSpl(0, 20480, 22528))[bin];
    const float unguardedDb = (*withoutGuard->getThresholdsDbSpl(0, 20480, 22528))[bin];
    if (guardedDb > 55.0f - 15.0f) return "Quiet bass tone's threshold should stay well below it, was " + std::to_string(guardedDb);
    if (guardedDb > unguardedDb - 5.0f) return "The guard should lower the quiet tone's threshold";
    return true;
  }

  TestResult testDynamicModelLevelDependentSpreading() {
    // With level-dependent spreading, a loud (90 dB) 1 kHz tone masks further up (at 3 kHz) than
    // with the fixed spreading function, and a moderate (60 dB) one masks less (at 1.5 kHz)
    LoudnessCalibration calibration;
    DynamicMaskingModelOptions fixed;
    fixed.postMaskingDecayDbPerMs = 0.0f;
    DynamicMaskingModelOptions levelDependent = fixed;
    levelDependent.useLevelDependentSpreading = true;
    auto upwardMaskingDb = [&](float toneDbSpl, float atHz, const DynamicMaskingModelOptions& options) {
      auto model = runModel(PsychoacousticModelType::DynamicMasking,
        makeSine(1000.0f, calibration.dbSplToAmplitude(toneDbSpl), kSampleRate), options);
      const int bin = static_cast<int>(atHz / model->getFrequencyGrid().spacingHz);
      return (*model->getThresholdsDbSpl(0, 20480, 22528))[bin];
    };
    if (upwardMaskingDb(90.0f, 3000.0f, levelDependent) < upwardMaskingDb(90.0f, 3000.0f, fixed) + 10.0f) {
      return "A loud tone should mask further up with level-dependent spreading";
    }
    if (upwardMaskingDb(60.0f, 1500.0f, levelDependent) > upwardMaskingDb(60.0f, 1500.0f, fixed) - 4.0f) {
      return "A moderate tone should mask less far up with level-dependent spreading";
    }
    return true;
  }

  TestResult testPeaqModelSilenceFollowsThresholdOfHearing() {
    // In silence, PEAQ's internal ear noise and ear weighting set the mask. Each output frequency
    // gets only its share of a band's mask, so it reads below the (single tone) absolute
    // threshold, but it has the same shape: highest in the deep bass and the top octave, lowest
    // around 3 kHz
    auto model = runModel(PsychoacousticModelType::PeaqMasking, FloatArray(16384, 0.0f));
    FloatArrayPtr t = model->getThresholdsDbSpl(0, 4096, 8192);
    const FrequencyGrid& grid = model->getFrequencyGrid();
    auto at = [&](float hz) { return (*t)[static_cast<int>(hz / grid.spacingHz)]; };
    if (at(3000.0f) < -30.0f || at(3000.0f) > 0.0f) return "Silent mask at 3 kHz should be near 0 dB SPL";
    if (at(100.0f) < at(3000.0f) + 15.0f) return "Silent mask should rise in the bass";
    if (at(16000.0f) < at(3000.0f) + 15.0f) return "Silent mask should rise in the top octave";
    return true;
  }

  TestResult testPeaqModelToneMasking() {
    // A 1 kHz tone at 76 dB SPL masks well below its own level at 1 kHz (PEAQ's spreading is
    // normalized so a flat spectrum spreads to itself, which leaves a lone tone about 18 dB
    // down), masks further up in frequency than down, and doesn't reach 5 kHz
    const float toneDbSpl = 76.0f;
    LoudnessCalibration calibration;
    auto model = runModel(PsychoacousticModelType::PeaqMasking,
      makeSine(1000.0f, calibration.dbSplToAmplitude(toneDbSpl), kSampleRate));
    FloatArrayPtr t = model->getThresholdsDbSpl(0, 20480, 22528);
    const FrequencyGrid& grid = model->getFrequencyGrid();
    const FloatArray& ath = model->getAbsoluteThresholdsDbSpl();
    auto at = [&](float hz) { return (*t)[static_cast<int>(hz / grid.spacingHz)]; };
    if (at(1000.0f) < toneDbSpl - 25.0f || at(1000.0f) > toneDbSpl - 10.0f) {
      return "Mask at the tone should be 10-25 dB below it, got " + std::to_string(at(1000.0f));
    }
    if (at(1500.0f) < at(1000.0f / 1.5f) + 10.0f) return "Tone should mask more above it than below";
    if (at(5000.0f) > ath[static_cast<int>(5000.0f / grid.spacingHz)] + 3.0f) return "Tone shouldn't mask 5 kHz";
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
  runner.add("Psychoacoustics: dynamic model post-masking", testDynamicModelPostMasking);
  runner.add("Psychoacoustics: dynamic model level-dependent spreading", testDynamicModelLevelDependentSpreading);
  runner.add("Psychoacoustics: dynamic model bass minimum signal-to-mask", testDynamicModelBassMinimumSignalToMask);
  runner.add("Psychoacoustics: PEAQ model in silence follows the threshold of hearing", testPeaqModelSilenceFollowsThresholdOfHearing);
  runner.add("Psychoacoustics: PEAQ model tone masking", testPeaqModelToneMasking);
}
