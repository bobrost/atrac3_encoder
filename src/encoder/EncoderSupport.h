#pragma once

#include "atrac/AtracConstants.h"
#include "atrac/AtracFrame.h"
// #include "util/ArrayPool.h"

namespace EncoderSupport {

  // Gain compensation:
  // - apply prev frame curve to the 1st half of the input
  // - (optional) select single level for this curve first half, if any
  // - (optional) select gain compensation curve for 2nd half of this frame
  // - (optional) may create multiple gain curve attempts, including empty
  //SelectGainCompensation,
  struct GainCompensationEncoding {
    Atrac3Frame::GainCompensationSubbands data;
    //FloatArray gainCurve; // 256 samples
    int numBitsUsed = 0;
  };
  std::vector<GainCompensationEncoding> selectGainCompensation(
    const Atrac3::Atrac3Constants constants,
    const FloatArray& spectrum,
    int numEncodedSubbands,
    int bitBudget); // TODO: include relevant encoder options


  struct TonalGroupsEncoding {
    Atrac3Frame::TonalComponentGroupArray data;
    FloatArrayPtr encodedSpectrum;
    int numBitsUsed = 0;
  };
  std::vector<TonalGroupsEncoding> selectTonalGroups(
    const Atrac3::Atrac3Constants constants,
    const FloatArray& spectrum,
    int numEncodedSubbands,
    int bitBudget); // TODO: include relevant encoder options


  // Encode spectrum, trying to fill remaining bit budget
  // - (optional) Select how many subbands to encode in this frame,
  //   may affect the tonal groups encoding
  // - (optional) Select various approaches (CLC, VLC, 0-table)
  // - (optional) Reserve some bit budget for final correction step
  //EncodeSpectralBands,

  // An option for encoding the spectrum
  struct SpectrumEncoding {
    std::vector<Atrac3Frame::SpectralSubband> data;
    FloatArrayPtr encodedSpectrum;
    int numBitsUsed = 0;
  };
  std::vector<SpectrumEncoding> encodeSpectrum(
    const Atrac3::Atrac3Constants constants,
    const FloatArray& residualSpectrum,
    int numEncodedSubbands,
    int bitBudget); // TODO: include relevant encoder options
    

  // TODO
  // Calculate various forms of both perceptual and empirical quality,
  // (spectrum dB, rendered PCM rMSE) for both debugging and best
  // encoding attempt selection.
  // @return A numeric error value. Lower is preferred.
  float calculateEncodingError(
    const std::vector<FloatArrayPtr>& inputSubbands,
    const std::vector<FloatArrayPtr>& encodedSubbands,
    int numEncodedSubbands);


}

