#include "EncoderFrame.h"
#include "util/Logging.h"

namespace {
  constexpr const char* kLogCategory = "EncoderFrame";
}

#define ASSERT_EQ(value, expected) if (value!=expected) return false;
#define ASSERT_NE(value, badValue) if (value==badValue) return false;
#define ASSERT_RANGE(value, minValue, maxValue) if (value<minValue || value>maxValue) return false;

#define COUNT_ASSERT_NE(value, badValue, numBits) ASSERT_NE(value, badValue); totalBits += numBits;
#define COUNT_ASSERT_EQ(value, expected, numBits) ASSERT_EQ(value, expected); totalBits += numBits;
#define COUNT_ASSERT_RANGE(value, minValue, maxValue, numBits) ASSERT_RANGE(value, minValue, maxValue); totalBits += numBits;

// Get the indexing map from smaller tonal groups array into the larger subband flags array
std::vector<int> getTonalSubbandIndexing(const std::vector<bool>& encodedSubbandFlags) {
  std::vector<int> result;
  for (size_t i=0; i<encodedSubbandFlags.size(); ++i) {
    if (encodedSubbandFlags[i]) {
      result.push_back((int)i);
    }
  }
  return result;
}

bool areMantissasValid(
  const Atrac3::Atrac3Constants& constants,
  EncoderFrame::CodingMode codingMode,
  int tableSelector,
  const std::vector<EncoderFrame::Mantissa>& mantissas,
  int& outTotalNumBits) {
  outTotalNumBits = 0;
  for (const EncoderFrame::Mantissa& m : mantissas) {
    // TODO: verify value is in range, and numBits matches expected CLC or VLC size
    outTotalNumBits += m.numBits;
  }
  // TODO: if VLC table 1, values should be [-1,0,1] and every second value should have code/bitsize 0.
  // CLC should not use table 1.
  return true;
}

bool calculateFrameSize(
  const Atrac3::Atrac3Constants& constants,
  const EncoderFrame& frame,
  int& totalBits) {
  totalBits = 0;

  /*
  VERIFY:
  TonalComponent.values
    // Note: Mantissas size group.numValuesPerComponent (1 to 8),
    // unless truncated to end of 1024-value spectrum
    std::vector<Mantissa> values;

  TonalGroup.subbands size numEncodedSubbands
  */

  // LP2 header byte
  COUNT_ASSERT_EQ(frame.magicHeader, Atrac3::kMagicHeaderLP2, 6);
  COUNT_ASSERT_RANGE(frame.numEncodedSubbands, 1, 4, 2);

  // Gain compensation curves
  ASSERT_EQ((int)frame.gainCurves.size(), frame.numEncodedSubbands);
  for (const EncoderFrame::GainCurve& gc : frame.gainCurves) {
    COUNT_ASSERT_RANGE(gc.points.size(), 0, 7, 3);
    for (const EncoderFrame::GainPoint& p : gc.points) {
      COUNT_ASSERT_RANGE(p.levelCode, 0, 15, 4);
      COUNT_ASSERT_RANGE(p.locationCode, 0, 31, 5);
    }
  }

  // Tonal component groups
  const EncoderFrame::TonalGroupsArray& tga = frame.tonalGroups;
  COUNT_ASSERT_RANGE(tga.groups.size(), 0, 31, 5);
  if (!tga.groups.empty()) {
    COUNT_ASSERT_NE(tga.defaultCodingMode, EncoderFrame::CodingMode::Invalid, 2);
  }
  for (const EncoderFrame::TonalGroup& tg : tga.groups) {
    // Note: encodedSubbandFlags bit array for each group, size frame.numEncodedSubbands
    totalBits += frame.numEncodedSubbands;
    //COUNT_ASSERT_EQ(tg.encodedSubbandFlags.size(), frame.numEncodedSubbands, frame.numEncodedSubbands);
    COUNT_ASSERT_RANGE(tg.numValuesPerComponent, 1, 8, 3);
    COUNT_ASSERT_RANGE(tg.quantizationIndex, 2, 7, 3);
    if (tga.defaultCodingMode == EncoderFrame::CodingMode::PerComponent) {
      COUNT_ASSERT_RANGE(tg.groupCodingMode, 0, 1, 1);
    } else {
      ASSERT_EQ(tg.groupCodingMode, tga.defaultCodingMode);
    }
    /*
      std::vector<int> subbandIndexing = getTonalSubbandIndexing(tg.encodedSubbandFlags);
      ASSERT_EQ(tg.binsPerSubband.size(), subbandIndexing.size());
      for (size_t i=0; i<tg.binsPerSubband.size(); ++i) {
        int subbandIndex = subbandIndexing[i];
        for (int j=0; j<4; ++j) {
          const EncoderFrame::TonalBin& bin = tg.binsPerSubband[i][j];

        }
        for (const auto& bins : tg.binsPerSubband) {
    
        }
      }
      // TODO bins per subband
      //std::vector<std::array<TonalBin,4>> binsPerSubband; // 4 bins for each subband in encodedSubbandFlags
      ASSERT_RANGE(totalNumComponentsInGroup, 0, 64);
      struct TonalGroup {
        std::vector<bool> encodedSubbandFlags; // size numEncodedSubbands
        int numValuesPerComponent; // 3 bits (1 to 8)
        int quantizationIndex; // 3 bits (0 to 7, but must be 2 or greater) CLC step size, or VLC Huffman table index
        CodingMode groupCodingMode; // 1 bit if (defaultCodingMode==PerComponent), otherwise equal to defaultCodingMode
        std::vector<std::array<TonalBin,4>> binsPerSubband; // 4 bins for each subband in encodedSubbandFlags
        // Note: Max of 64 total TonalComponents allowed per group
      };
    */
  }

  // Spectral encoding bins
  const EncoderFrame::SpectralBlocksArray& sba = frame.spectralBlocks;
  int numBlocks = (int)sba.blocks.size();
  COUNT_ASSERT_RANGE(numBlocks, 1, 32, 5);
  COUNT_ASSERT_RANGE(sba.codingMode, 0, 1, 1); // coding mode for all blocks
  // Note: Here we are counting the bits out of bitstream order.
  // In the bitstream, it is the full array of tableSelectors, then
  // conditional array of scaleFactorIndex, then
  // conditional array of mantissa value arrays
  for (int blockIndex=0; blockIndex<numBlocks; ++blockIndex) {
    const EncoderFrame::SpectralBlock& block = sba.blocks[blockIndex];
    COUNT_ASSERT_RANGE(block.tableSelector, 0, 7, 3);
    if (block.tableSelector > 0) {
      COUNT_ASSERT_RANGE(block.scaleFactorIndex, 0, 63, 6);
      int bfuStart = 0;
      int bfuSize = 0;
      constants.getSpectralSubbandOffsets(blockIndex, bfuStart, bfuSize);
      ASSERT_EQ((int)block.values.size(), bfuSize);
      int totalMantissaBits = 0;
      if (!areMantissasValid(constants, sba.codingMode, block.tableSelector, block.values, totalMantissaBits)) {
        LogVerbose(kLogCategory, "block %d has invalid mantissas", blockIndex);
        return false;
      }
      totalBits += totalMantissaBits;
    }
  }
  return true;
}

int EncoderFrame::calculateFrameSizeBits(const Atrac3::Atrac3Constants& constants) const {
  int result = 0;
  if (!calculateFrameSize(constants, *this, result)) {
    return -1;
  }
  return result;
}

bool EncoderFrame::isFrameValid(const Atrac3::Atrac3Constants& constants, int maxBits) const {
  int totalBits = 0;
  if (!calculateFrameSize(constants, *this, totalBits)) {
    LogError(kLogCategory, "Unable to calculate frame size");
    return false;
  }
  return (totalBits <= maxBits);
}

bool outputMantissas(const std::vector<EncoderFrame::Mantissa>& mantissas, IBitstreamWriter& writer) {
  for (const auto& m : mantissas) {
    if (!writer.writeBits(m.bitCode, m.numBits)) {
      return false;
    }
  }
  return true;
}


bool outputLp2FrameToWriter(
    const Atrac3::Atrac3Constants& constants,
    const EncoderFrame& frame,
    int maxBits,
    IBitstreamWriter& writer) {
  if (!frame.isFrameValid(constants, maxBits)) {
    LogError(kLogCategory, "Frame is invalid, unable to write to bitstream");
    return false;
  }
  size_t startTotalBits = writer.getNumBitsWritten();

  // Frame header
  writer.writeBits(frame.magicHeader, 6);
  writer.writeBits(frame.numEncodedSubbands-1, 2);

  // Gain compensation curves
  for (const EncoderFrame::GainCurve& gc : frame.gainCurves) {
    writer.writeBits((int)gc.points.size(), 3);
    for (const EncoderFrame::GainPoint& p : gc.points) {
      writer.writeBits(p.levelCode, 4);
      writer.writeBits(p.locationCode, 5);
    }
  }

  // Tonal Groups Array
  const EncoderFrame::TonalGroupsArray& tga = frame.tonalGroups;
  writer.writeBits((int)tga.groups.size(), 5); // Num tonal groups

  if (!tga.groups.empty()) {
    writer.writeBits(tga.defaultCodingMode, 2);

    // Write each tonal group
    for (const EncoderFrame::TonalGroup& tg : tga.groups) {
      // Flags array of which subbands are encoded (size frame.numEncodedSubbands)
      for (const auto& sb : tg.subbands) {
        writer.writeBit(sb.isEncoded ? 1 : 0);
      }
      // Encoding parameters for this group
      writer.writeBits(tg.numValuesPerComponent-1, 3);
      writer.writeBits(tg.quantizationIndex, 3);
      if (tga.defaultCodingMode == EncoderFrame::CodingMode::PerComponent) {
        writer.writeBit(tg.groupCodingMode);
      }

      // Nested loop over all subbands encoded for this group, and their 4 bins with component arrays
      const int numSubbandsInGroup = static_cast<int>(tg.subbands.size());
      for (int subbandIndex=0; subbandIndex<numSubbandsInGroup; ++subbandIndex) {
        const auto& sb = tg.subbands[subbandIndex];
        if (sb.isEncoded) {
          for (int subBinIndex = 0; subBinIndex < 4; ++subBinIndex) {
            const auto& bin = sb.bins[subBinIndex];
            writer.writeBits(bin.components.size(), 3);
            // 16 Bins, 64 frequencies each = full 1024 frequency spectrum
            int tonalBinIndex = subbandIndex * 4 + subBinIndex;
            // Components in the bin
            for (const auto& c : bin.components) {
              writer.writeBits(c.scaleFactorIndex, 6);
              writer.writeBits(c.startOffset, 6);
              int startFreq = tonalBinIndex * 64 + c.startOffset;
              int numFreq = std::min(tg.numValuesPerComponent, Atrac3::kNumFrequenciesInSpectrum - startFreq);
              if (!outputMantissas(c.values, writer)) {
                return false;
              }
            }
          }
        }
      }
    }
  }

  
  // Spectral blocks header
  const EncoderFrame::SpectralBlocksArray& sp = frame.spectralBlocks;
  writer.writeBits(sp.blocks.size()-1, 5); // Num blocks is 1-indexed, so we need at least 1 block to be valid
  writer.writeBit(sp.codingMode);

  // Spectral block table selectors (full array, 3 bits per block)
  for (const EncoderFrame::SpectralBlock& b : sp.blocks) {
    writer.writeBits(b.tableSelector, 3);
  }
  // Spectral block scale factor indices (sparse array)
  for (const EncoderFrame::SpectralBlock& b : sp.blocks) {
    if (b.tableSelector > 0) {
      writer.writeBits(b.scaleFactorIndex, 6);
    }
  }
  // Spectral block mantissas (sparse array)
  for (int blockIndex=0, n = sp.blocks.size(); blockIndex<n; ++blockIndex) {
    const auto& b = sp.blocks[blockIndex];
    if (b.tableSelector > 0) {
      int freqStart = -1;
      int numFreq = -1;
      if (!constants.getSpectralSubbandOffsets(blockIndex, freqStart, numFreq)) {
        LogError(kLogCategory, "Couldn't get BFU offsets for block %d\n", blockIndex);
        return false;
      }
      if (!outputMantissas(/*constants, sp.codingMode, b.tableSelector, */b.values, writer)) {
        LogError(kLogCategory, "Failed to write mantissas for spectral block %d\n", blockIndex);
        return false;
      }
    }
  }

  // Make sure this didn't go over the maximum size limit
  size_t endTotalBits = writer.getNumBitsWritten();
  int bitsWritten = (int)(endTotalBits - startTotalBits);
  return (bitsWritten <= maxBits);
}


bool EncoderFrame::initEmptyFrame(int numEncodedSubbands_) {
  if (numEncodedSubbands_ < 1 || numEncodedSubbands_ > 4) {
    LogError(kLogCategory, "Cannot init an EncoderFrame with %d subbands (must be 1-4)", numEncodedSubbands_);
    return false;
  }
  EncoderFrame& frame = *this;
  frame.numEncodedSubbands = numEncodedSubbands_;
  frame.gainCurves.clear();
  frame.gainCurves.resize(numEncodedSubbands); // must have gain curves to match subbands
  frame.tonalGroups = EncoderFrame::TonalGroupsArray();

  // Every frame must have at least one spectral block, even if it is empty
  frame.spectralBlocks.codingMode = EncoderFrame::CodingMode::VariableLength;
  frame.spectralBlocks.blocks.clear();
  frame.spectralBlocks.blocks.resize(1); // assign the default zero-data block
  return true;
}
