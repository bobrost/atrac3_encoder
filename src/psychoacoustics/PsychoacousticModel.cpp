#include "psychoacoustics/PsychoacousticModel.h"
#include "psychoacoustics/AbsoluteMaskingModel.h"
#include "psychoacoustics/DynamicMaskingModel.h"
#include "psychoacoustics/PeaqMaskingModel.h"

namespace Psychoacoustics {

  FrequencyGrid FrequencyGrid::atrac3Spectrum(int sampleRate) {
    constexpr int kNumFrequencies = 1024;
    FrequencyGrid grid;
    grid.spacingHz = static_cast<float>(sampleRate) * 0.5f / static_cast<float>(kNumFrequencies);
    grid.firstHz = grid.spacingHz * 0.5f;
    grid.count = kNumFrequencies;
    return grid;
  }

  FrequencyGrid FrequencyGrid::fftBins(int sampleRate, int fftSize) {
    FrequencyGrid grid;
    grid.firstHz = 0.0f;
    grid.spacingHz = static_cast<float>(sampleRate) / static_cast<float>(fftSize);
    grid.count = fftSize / 2 + 1;
    return grid;
  }

  const char* getModelTypeName(PsychoacousticModelType type) {
    switch (type) {
      case PsychoacousticModelType::AbsoluteThreshold: return "ath";
      case PsychoacousticModelType::DynamicMasking: return "masking";
      case PsychoacousticModelType::PeaqMasking: return "peaq";
    }
    return "unknown";
  }

  bool parseModelTypeName(const std::string& name, PsychoacousticModelType& outType) {
    for (PsychoacousticModelType type : {
        PsychoacousticModelType::AbsoluteThreshold, PsychoacousticModelType::DynamicMasking,
        PsychoacousticModelType::PeaqMasking}) {
      if (name == getModelTypeName(type)) {
        outType = type;
        return true;
      }
    }
    return false;
  }

  IPsychoacousticModel::IPsychoacousticModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid)
      : _arrayPool(arrayPool ? arrayPool : ArrayPool::shared()),
        _calibration(calibration),
        _sampleRate(sampleRate),
        _frequencyGrid(frequencyGrid) {
    _absoluteThresholdsDbSpl.resize(std::max(0, _frequencyGrid.count));
    for (int k = 0; k < _frequencyGrid.count; ++k) {
      _absoluteThresholdsDbSpl[k] = getAbsoluteThresholdOfHearingDbSpl(_frequencyGrid.getHz(k));
    }
  }

  FloatArrayPtr IPsychoacousticModel::copyAbsoluteThresholds() const {
    FloatArrayPtr result = _arrayPool->acquireFloats(_absoluteThresholdsDbSpl.size());
    copyArrayValues(_absoluteThresholdsDbSpl.data(), result->data(), _absoluteThresholdsDbSpl.size());
    return result;
  }

  std::unique_ptr<IPsychoacousticModel> createPsychoacousticModel(
      PsychoacousticModelType type,
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid,
      const DynamicMaskingModelOptions* maskingOptions) {
    switch (type) {
      case PsychoacousticModelType::AbsoluteThreshold:
        return std::make_unique<AbsoluteMaskingModel>(arrayPool, calibration, sampleRate, frequencyGrid);
      case PsychoacousticModelType::DynamicMasking:
        return std::make_unique<DynamicMaskingModel>(arrayPool, calibration, sampleRate, frequencyGrid,
          maskingOptions ? *maskingOptions : DynamicMaskingModelOptions());
      case PsychoacousticModelType::PeaqMasking:
        return std::make_unique<PeaqMaskingModel>(arrayPool, calibration, sampleRate, frequencyGrid);
    }
    return nullptr;
  }

} // namespace
