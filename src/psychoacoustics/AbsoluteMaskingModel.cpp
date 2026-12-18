#include "psychoacoustics/AbsoluteMaskingModel.h"

namespace Psychoacoustics {

  AbsoluteMaskingModel::AbsoluteMaskingModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid)
      : IPsychoacousticModel(arrayPool, calibration, sampleRate, frequencyGrid) {}

  FloatArrayPtr AbsoluteMaskingModel::getThresholdsDbSpl(int channel, int64_t startSample, int64_t endSample) const {
    return copyAbsoluteThresholds();
  }

} // namespace
