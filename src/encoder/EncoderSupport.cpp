#include "EncoderSupport.h"

namespace EncoderSupport {

  std::vector<GainCompensationEncoding> selectGainCompensation(
    const Atrac3::Atrac3Constants constants,
    const FloatArray& spectrum,
    int numEncodedSubbands,
    int bitBudget) {
    return {{}};
  }

  std::vector<TonalGroupsEncoding> selectTonalGroups(
    const Atrac3::Atrac3Constants constants,
    const FloatArray& spectrum,
    int numEncodedSubbands,
    int bitBudget) {
    return {{}};
  }

  std::vector<SpectrumEncoding> encodeSpectrum(
    const Atrac3::Atrac3Constants constants,
    const FloatArray& residualSpectrum,
    int numEncodedSubbands,
    int bitBudget) {
    // A very basic encoding for now, with only one option
    SpectrumEncoding result;
    result.numBitsUsed = 0;

    
    //constants.huffmanTables
    // TODO do some kind of encoding! CLC at the very least.
    return {{}};
  }

  float calculateEncodingError(
    const std::vector<FloatArrayPtr>& inputSubbands,
    const std::vector<FloatArrayPtr>& encodedSubbands,
    int numEncodedSubbands) {
    float sum = 0.0f;
    for (int i=0; i<Atrac3::kNumSubbands; ++i) {
      sum += getRMSE(*inputSubbands[i], *encodedSubbands[i]);
    }
    return sum / 4.0f;
  }


}

