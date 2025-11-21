#pragma once

#include "EncoderFrame.h"
#include "atrac/AtracConstants.h"
#include "CodingTable.h"

namespace EncodingAlgorithms {

  class EncodingConstants {
  public:
    EncodingConstants(const Atrac3::Atrac3Constants& constants);

    std::vector<HuffmanCodingTable> vlcTables;
    std::vector<ConstantLengthCodingTable> clcTables;
    VlcTable1IndirectCoding vlcIndirection;
  };

  using Mantissa = EncoderFrame::Mantissa;
  using CodingMode = EncoderFrame::CodingMode;

  // Calculate the maximum absolute value for a range of values
  float getAbsMax(const float* values, int startOffset, int numValues);

  // Calculate the root mean squared (like rMSE relative to 0) for a range of values
  float getRootMeanSquared(const float* values, int startOffset, int numValues);

  // Select the lowest scale factor index that will fully encompass the given maximum absolute value
  int selectScaleFactorIndex(const Atrac3::Atrac3Constants& constants, float maxAbsValue);

  // TODO: return a shared_ptr buffer, or null if error
  bool encodeMantissas(
    const Atrac3::Atrac3Constants& atracConstants,
    const EncodingConstants& constants,
    const float* values, int startOffset, int numValues,
    CodingMode codingMode,
    int scaleFactorIndex,
    int codingTableIndex,
    std::vector<Mantissa>& result);

  // Subtract the quantized and scaled mantissa values from the given spectrum, in-place
  // @param mantissas The mantissa values to subtract
  // @param spectrum The spectrum to modify in place
  // @param startOffset Beginning of the frequency range to modify
  // @param numValues Size of the frequency range, must match mantissas.size()
  bool subtractMantissasFromSpectrum(
    const std::vector<Mantissa>& mantissas,
    float* spectrum, int startOffset, int numValues);

} // namespace
