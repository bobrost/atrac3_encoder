#pragma once

#include "psychoacoustics/PsychoacousticModel.h"

namespace Psychoacoustics {

  // The simplest model: the absolute threshold of hearing at all times, regardless of the
  // signal (no masking). It needs no analysis, so it's always ready and ignores its input.
  class AbsoluteMaskingModel : public IPsychoacousticModel {
  public:
    // See IPsychoacousticModel's constructor
    AbsoluteMaskingModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid);

    const char* getName() const override { return "absolute threshold of hearing"; }
    void processStereoInput(const float* left, const float* right, size_t numSamples) override {}
    void processStreamEnd() override {}
    bool isReadyThrough(int64_t endSample) const override { return true; }
    FloatArrayPtr getThresholdsDbSpl(int channel, int64_t startSample, int64_t endSample) const override;
    void discardBefore(int channel, int64_t sample) override {}
  };

} // namespace
