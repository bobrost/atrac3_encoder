#pragma once

#include <vector>
#include <array>
#include "../atrac/AtracConstants.h"
#include "../io/Bitstream.h"

namespace EncodingAlgorithms {
  //forward reference
  class EncodingConstants;
}

// Moving parts to Atrac3Encoder_v2
struct EncoderFrame {

  enum CodingMode { VariableLength=0, ConstantLength=1,Invalid=2, PerComponent=3 };

  // CLC or VLC encoded mantissa value (Variable size, max 8 bits)
  // Used in both tonal components and spectral blocks.
  // CLC may not use table 1.
  // VLC table 1 encodes a pair of [-1,0,1] mantissas per single encoded indirection;
  // the mantissas array must be even size, with every second one having numBits 0.
  struct Mantissa {
    int numBits; // Encoded size in bits
    int bitCode; // (numBits size) The encoded value
    int value; // The mantissa value
    float scaledValue; // The value, based on mantissa, quantization, and scale factor
  };

  struct GainPoint {
    int levelCode; // 4 bits (0 to 15)
    int locationCode; // 5 bits (0 to 31)
  };
  struct GainCurve {
    // 3 bits (0 to 7): numGainPoints
    std::vector<GainPoint> points; // (9 bits each)
  };

  struct TonalComponent {
    int scaleFactorIndex; // 6 bits (0 to 63) table lookup index
    int startOffset; // 6 bits (0 to 63) frequency offset within bin
    // Note: tonalBinIndex = (subbandIndex * 4 + binIndexInSubband)

    // Note: Mantissas size group.numValuesPerComponent (1 to 8),
    // unless truncated to end of 1024-value spectrum
    std::vector<Mantissa> values;
  };

  struct TonalGroup {
    struct TonalBin {
      // 3 bits (0 to 7): numComponents
      std::vector<TonalComponent> components;
    };
    struct TonalSubband {
      bool isEncoded = false; // 1 bit (initial bit array in the group)
      std::array<TonalBin,4> bins; // only if isEncoded
    };

    // First: Encode the subband[i].isEncoded bit array, for numEncodedSubbands
    //std::vector<bool> encodedSubbandFlags; // size numEncodedSubbands
    int numValuesPerComponent; // 3 bits (1 to 8)
    int quantizationIndex; // 3 bits (0 to 7, but must be 2 or greater) CLC step size, or VLC Huffman table index
    CodingMode groupCodingMode; // 1 bit if (defaultCodingMode==PerComponent), otherwise equal to defaultCodingMode
    //std::vector<std::array<TonalBin,4>> binsPerSubband; // 4 bins for each subband in encodedSubbandFlags
    std::vector<TonalSubband> subbands; // size numEncodedSubbands

    // Note: Max of 64 total TonalComponents allowed per group
  };

  struct TonalGroupsArray {
    // 5 bits (0 to 31): numTonalGroups. Stop writing tonal data if 0 groups
    CodingMode defaultCodingMode = CodingMode::ConstantLength; // 2 bits (if numTonalGroups > 0)
    std::vector<TonalGroup> groups;
  };

  struct SpectralBlock {
    // Calculated values
    //int bandIndex; // 0 to 31
    int bfuStartFrequency = 0; // from BFU lookup table based on index
    int bfuNumFrequencies = 0; // from BFU lookup table based on index

    // Encoded values
    int tableSelector = 0; // 3 bits (0 to 7) (0 = not encoded)
    int scaleFactorIndex = 0; // 6 bits (0 to 63), unless tableSelector==0 (then implicit 0)
    std::vector<Mantissa> values; // size numFrequencies
  };
  struct SpectralBlocksArray {
    // 5 bits (1 to 32): numBlocks
    CodingMode codingMode = CodingMode::ConstantLength; // 1 bit (applies to all blocks)
    // First encode array of blocks[i].tableSelector
    // Then encode array of blocks[i].scaleFactorIndex, only for blocks with non-zero tableSelector
    // Then encode blocks[i] with non-zero tableSelector
    std::vector<SpectralBlock> blocks; // numBlocks in size, with conditional encoding based on tableSelector
  };

  int magicHeader = Atrac3::kMagicHeaderLP2; // LP2, 6 bits (0x28)
  int numEncodedSubbands; // 2 bits (1 to 4)
  std::vector<GainCurve> gainCurves; // size numEncodedSubbands
  TonalGroupsArray tonalGroups;
  SpectralBlocksArray spectralBlocks;


  // @param numEncodedSubbands Must be 1 through 4, inclusive
  bool initEmptyFrame(int numEncodedSubbands);

  // Check whether the frame structure is valid
  bool isFrameValid(const Atrac3::Atrac3Constants& constants, int maxBits) const;

  // @return The size of the frame data in bits, or -1 if invalid
  int calculateFrameSizeBits(const Atrac3::Atrac3Constants& constants) const;

};




// Convert a sound unit frame to a valid LP2 byte block.
// @param maxBits Maximum number of bits allowed for the block
// @return Whether successful
bool outputLp2FrameToWriter (
  const Atrac3::Atrac3Constants& constants,
  const EncoderFrame& frame,
  int maxBits,
  IBitstreamWriter& writer);
