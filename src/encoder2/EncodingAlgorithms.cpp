#include "EncodingAlgorithms.h"
#include "CodingTable.h"

namespace EncodingAlgorithms {

  EncodingConstants::EncodingConstants(const Atrac3::Atrac3Constants& constants)
    : vlcIndirection(VlcTable1IndirectCoding(constants.huffmanTables[1], constants.vlcTable1Mantissas)) {
    const auto& h = constants.huffmanTables;
    vlcTables = {
      {h[0]}, {h[1]}, {h[2]}, {h[3]},
      {h[4]}, {h[5]}, {h[6]}, {h[7]}
    };
    const auto& nb = constants.constantLengthNumBits;
    const auto& mq = constants.maxQuantization;
    clcTables = {
      {nb[0], mq[0]}, {nb[1], mq[1]}, {nb[2], mq[2]}, {nb[3], mq[3]},
      {nb[4], mq[4]}, {nb[5], mq[5]}, {nb[6], mq[6]}, {nb[7], mq[7]},
    };
  }


  float getAbsMax(const float* values, int startOffset, int numValues) {
    float result = 0.0f;
    for (int i=0; i<numValues; ++i) {
      result = std::max(result, std::abs(values[startOffset+i]));
    }
    return result;
  }

  float getRootMeanSquared(const float* values, int startOffset, int numValues) {
    if (numValues <= 0) {
      return 0.0f;
    }
    float sum = 0.0f;
    float oneOverN = 1.0f / static_cast<float>(numValues);
    for (int i=0; i<numValues; ++i) {
      float v = values[startOffset+i];
      sum += (v*v*oneOverN);
    }
    return std::sqrtf(sum);
  }

  int selectScaleFactorIndex(const Atrac3::Atrac3Constants& constants, float maxAbsValue) {
    // Find the first scale factor that is greater than or equal to the given maxAbsValue
    // Note: We could do a direct logarithmic calculation, since the scale factors are an exponential table
    const FloatArray& scaleFactors = constants.scaleFactors;
    int n = static_cast<int>(scaleFactors.size());
    for (int i=0; i<n; ++i) {
      if (scaleFactors[i] >= maxAbsValue) {
        return i;
      }
    }
    return n-1;
  }

  // Note: Not for tables 0 or 1, since those are special case (empty table, or [-1,0,1] paired indirection)
  bool calculateMantissas(
    const ICodingTable& table,
    const float* values, int startOffset, int numValues,
    float valuesScaleFactor,
    std::vector<Mantissa>& result) {

    //const float inverseQuantization = table.getInverseQuantization();
    // The output scale converts from integer mantissa values to the output PCM values.
    // Since a mantissa is a fraction of the quantization range, multiplying by inverseQuantization
    // gets it into roughly 0-1 normalized range. The lookup of the scaleFactorIndex then
    // scales that fraction to get the output amplitude.
    const float outputScale = valuesScaleFactor * table.getInverseQuantization();
    result.resize(numValues);
    for (int i=0; i<numValues; ++i) {
      float value = values[startOffset + i] / outputScale;
      ICodingTable::Entry e = table.encodeWithRounding(value);
      // TODO: return false if failed to encode?
      result[i] = {
        .numBits = e.numBits,
        .bitCode = e.bitCode,
        .value = e.value,
        .scaledValue = static_cast<float>(e.value) * outputScale,
      };
    }
    return true;
  }

  bool encodeMantissas(
      const Atrac3::Atrac3Constants& atracConstants,
      const EncodingConstants& encodingConstants,
      const float* values, int startOffset, int numValues,
      CodingMode codingMode,
      int scaleFactorIndex,
      int codingTableIndex,
      std::vector<Mantissa>& result) {

    // Note: For tonal components, codingTableIndex >= 2, because table 0 is empty, and
    // the indirection table is only useful for spectral noise due to its [-1,0,1] resolution)

    // The 0-table is implicitly empty
    if (codingTableIndex == 0) {
      result.clear();
      return true;
    }

    const float scaleFactor = atracConstants.getScaleFactor(scaleFactorIndex);

    // The VLC table 1 uses indirection to convert a single encoded index into an
    // ordered pair from the [-1,0,1] value set
    if (codingTableIndex == 1 && codingMode == CodingMode::VariableLength) {
      // It must be an even number of values
      if (numValues % 2 != 0) return false;
      result.resize(numValues/2);
      for (int i=0; i<numValues; i+=2) {
        ICodingTable::Entry e = encodingConstants.vlcIndirection.encodeWithRounding(
          values[startOffset+i], values[startOffset+i+1]);
        result[i/2] = {
          .numBits=e.numBits,
          .bitCode=e.bitCode,
          .value=e.value,
          .scaledValue = static_cast<float>(e.value) * scaleFactor,
        };
      }
      return true;
    }

    // Otherwise, split by standard VLC or CLC coding
    if (codingMode == CodingMode::VariableLength) {
      const ICodingTable& table = encodingConstants.vlcTables[codingTableIndex];
      return calculateMantissas(table, values, startOffset, numValues, scaleFactor, result);
    } else if (codingMode == CodingMode::ConstantLength) {
      const ICodingTable& table = encodingConstants.clcTables[codingTableIndex];
      return calculateMantissas(table, values, startOffset, numValues, scaleFactor, result);
    }
    return false;
  }

} // namespace
