#include "EncodingAlgorithms.h"
#include "CodingTable.h"
#include "util/MathUtil.h"
#include <algorithm>
#include <cmath>
#include <limits>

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

  void preserveQuantizedEnergy(const float* targets, int* quantized, int numValues, int maxMagnitude) {
    // Values whose fractional part lies within 0.25 of the halfway point could reasonably round
    // either way: those are the candidates, closest to halfway first
    double targetEnergy = 0.0, quantizedEnergy = 0.0;
    std::vector<std::pair<float, int>> candidates;
    for (int i = 0; i < numValues; ++i) {
      const float magnitude = std::fabs(targets[i]);
      targetEnergy += static_cast<double>(magnitude) * magnitude;
      quantizedEnergy += static_cast<double>(quantized[i]) * quantized[i];
      const float distanceFromHalf = std::fabs(magnitude - std::floor(magnitude) - 0.5f);
      if (distanceFromHalf < 0.25f) {
        candidates.push_back({distanceFromHalf, i});
      }
    }
    std::sort(candidates.begin(), candidates.end());

    // Too little energy: round candidates that went toward zero away from it instead. Too much:
    // round candidates that went away from zero toward it. Keep each change that brings the
    // quantized energy closer to the target
    const bool isTooQuiet = quantizedEnergy < targetEnergy;
    for (const auto& candidate : candidates) {
      const int i = candidate.second;
      const int current = quantized[i];
      const float magnitude = std::fabs(targets[i]);
      int changed = current;
      if (isTooQuiet && std::abs(current) < magnitude && std::abs(current) < maxMagnitude) {
        changed = (targets[i] >= 0.0f) ? current + 1 : current - 1;
      } else if (!isTooQuiet && std::abs(current) > magnitude) {
        changed = (current > 0) ? current - 1 : current + 1;
      } else {
        continue;
      }
      const double newEnergy = quantizedEnergy - static_cast<double>(current) * current +
        static_cast<double>(changed) * changed;
      if (std::fabs(newEnergy - targetEnergy) < std::fabs(quantizedEnergy - targetEnergy)) {
        quantized[i] = changed;
        quantizedEnergy = newEnergy;
      }
    }
  }

  bool encodeMantissas(
      const Atrac3::Atrac3Constants& atracConstants,
      const EncodingConstants& encodingConstants,
      const float* values, int startOffset, int numValues,
      CodingMode codingMode,
      int scaleFactorIndex,
      int codingTableIndex,
      std::vector<Mantissa>& result,
      bool preserveEnergy) {

    // Note: For tonal components, codingTableIndex >= 2, because table 0 is empty, and
    // the indirection table is only useful for spectral noise due to its [-1,0,1] resolution)

    // The 0-table is implicitly empty
    if (codingTableIndex == 0) {
      result.clear();
      return true;
    }

    // The VLC table 1 uses indirection to convert a single encoded index into an ordered pair
    // from the [-1,0,1] value set, so it needs an even number of values
    const bool isPairTable = (codingTableIndex == 1 && codingMode == CodingMode::VariableLength);
    if (isPairTable && numValues % 2 != 0) {
      return false;
    }
    const ICodingTable* table = nullptr;
    if (!isPairTable) {
      if (codingMode == CodingMode::VariableLength) {
        table = &encodingConstants.vlcTables[codingTableIndex];
      } else if (codingMode == CodingMode::ConstantLength) {
        table = &encodingConstants.clcTables[codingTableIndex];
      } else {
        return false;
      }
    }
    const int minValue = isPairTable ? -1 : table->getMin();
    const int maxValue = isPairTable ? 1 : table->getMax();

    // The output scale converts from integer mantissa values to spectrum values. Since a
    // mantissa is a fraction of the quantization range, multiplying by inverseQuantization gets
    // it into roughly 0-1 normalized range, and the scale factor scales that to the block's level
    const float inverseQuantization = isPairTable ?
      atracConstants.inverseQuantization[1] : table->getInverseQuantization();
    const float outputScale = atracConstants.getScaleFactor(scaleFactorIndex) * inverseQuantization;

    // Quantize: each value in mantissa units, rounded to the nearest valid mantissa
    std::vector<float> targets(numValues);
    std::vector<int> quantized(numValues);
    for (int i = 0; i < numValues; ++i) {
      targets[i] = values[startOffset + i] / outputScale;
      quantized[i] = std::clamp(static_cast<int>(std::lround(targets[i])), minValue, maxValue);
    }
    if (preserveEnergy) {
      preserveQuantizedEnergy(targets.data(), quantized.data(), numValues, std::min(-minValue, maxValue));
    }

    // Encode. For the pair table, the first value of each pair carries the shared code, and the
    // second has a 0-bit (empty) code
    result.resize(numValues);
    for (int i = 0; i < numValues; ++i) {
      ICodingTable::Entry e;
      if (isPairTable) {
        e = (i % 2 == 0) ? encodingConstants.vlcIndirection.encodePair(quantized[i], quantized[i + 1]) :
          ICodingTable::Entry{};
      } else {
        e = table->encode(quantized[i]);
      }
      result[i] = {
        .numBits = isPairTable && (i % 2 == 1) ? 0 : e.numBits,
        .bitCode = isPairTable && (i % 2 == 1) ? 0 : e.bitCode,
        .value = quantized[i],
        .scaledValue = static_cast<float>(quantized[i]) * outputScale,
      };
    }
    return true;
  }

  float calculatePerceptualErrorCost(
      const float* spectrum, int startOffset, int numValues,
      const std::vector<Mantissa>& mantissas,
      const FloatArray& hearingThresholds) {
    const bool isEncoded = !mantissas.empty();
    float cost = 0.0f;
    for (int i = 0; i < numValues; ++i) {
      const int k = startOffset + i;
      const float decoded = isEncoded ? mantissas[i].scaledValue : 0.0f;
      const float error = std::fabs(spectrum[k] - decoded);
      const float threshold = hearingThresholds[k];
      if (error > threshold) {
        const float dbAboveThreshold = gainToDecibels(error / threshold);
        cost += dbAboveThreshold * dbAboveThreshold;
      }
    }
    return cost;
  }

  float calculateLevelErrorDb(
      const float* spectrum, int startOffset, int numValues,
      const std::vector<Mantissa>& mantissas,
      const FloatArray& thresholds) {
    const bool isEncoded = !mantissas.empty();
    double sourceEnergy = 0.0, decodedEnergy = 0.0, thresholdEnergy = 0.0;
    for (int i = 0; i < numValues; ++i) {
      const int k = startOffset + i;
      const double decoded = isEncoded ? mantissas[i].scaledValue : 0.0;
      sourceEnergy += static_cast<double>(spectrum[k]) * spectrum[k];
      decodedEnergy += decoded * decoded;
      thresholdEnergy += static_cast<double>(thresholds[k]) * thresholds[k];
    }
    if (sourceEnergy <= thresholdEnergy) {
      return 0.0f; // The whole block is inaudible
    }
    const float audibleDb = powerRatioToDecibels(static_cast<float>(sourceEnergy / thresholdEnergy));
    if (decodedEnergy <= 0.0) {
      return audibleDb;
    }
    const float levelDb = std::fabs(powerRatioToDecibels(static_cast<float>(decodedEnergy / sourceEnergy)));
    return std::min(levelDb, audibleDb);
  }

  namespace {
    constexpr int kNumTables = 8;
    constexpr int kNumBlocks = 32;
    // Bits for the spectral blocks array header: 5-bit block count and 1-bit coding mode
    constexpr int kSpectralHeaderBits = 6;
    // Bits per block for its table selector, always present for every block in the array
    constexpr int kTableSelectorBits = 3;
    // Bits per encoded block for its scale factor index
    constexpr int kScaleFactorBits = 6;

    // One way to encode a single block: its size and resulting perceptual error
    struct BlockOption {
      bool isValid = false;
      int bits = 0; // scale factor and mantissa bits (excludes the always-present table selector)
      float cost = 0.0f;
      // Quantization noise energy over threshold energy, in dB
      float noiseToMaskDb = 0.0f;
      int scaleFactorIndex = 0;
    };

    struct AllocationResult {
      bool isValid = false;
      float totalCost = 0.0f;
      int totalBits = 0;
      std::array<int, kNumBlocks> tables = {};
    };

    // Greedy allocation plus bit-trading refinement for one coding mode, given each block's options
    AllocationResult allocateForOptions(
        const std::array<std::array<BlockOption, kNumTables>, kNumBlocks>& options, int budgetBits) {
      AllocationResult r;
      r.tables.fill(0);
      int usedBits = 0;

      auto fillGreedily = [&]() {
        while (true) {
          int bestBlock = -1, bestTable = -1;
          float bestEfficiency = 0.0f;
          for (int b = 0; b < kNumBlocks; ++b) {
            const BlockOption& current = options[b][r.tables[b]];
            for (int t = 0; t < kNumTables; ++t) {
              const BlockOption& o = options[b][t];
              if (!o.isValid || t == r.tables[b]) continue;
              const float costReduction = current.cost - o.cost;
              const int extraBits = o.bits - current.bits;
              if (costReduction <= 0.0f || usedBits + extraBits > budgetBits) continue;
              const float efficiency = (extraBits <= 0) ?
                std::numeric_limits<float>::infinity() : costReduction / static_cast<float>(extraBits);
              if (efficiency > bestEfficiency) {
                bestEfficiency = efficiency;
                bestBlock = b;
                bestTable = t;
              }
            }
          }
          if (bestBlock < 0) return;
          usedBits += options[bestBlock][bestTable].bits - options[bestBlock][r.tables[bestBlock]].bits;
          r.tables[bestBlock] = bestTable;
        }
      };

      // Find the single most valuable trade: downgrade block j to fund an upgrade of block i that
      // doesn't otherwise fit. @return Whether a trade was made
      auto tradeOnce = [&]() {
        float bestNetGain = 0.0f;
        int bestI = -1, bestTi = -1, bestJ = -1, bestTj = -1;
        for (int i = 0; i < kNumBlocks; ++i) {
          const BlockOption& currentI = options[i][r.tables[i]];
          for (int ti = 0; ti < kNumTables; ++ti) {
            const BlockOption& upgrade = options[i][ti];
            if (!upgrade.isValid || ti == r.tables[i]) continue;
            const float gain = currentI.cost - upgrade.cost;
            const int bitsNeeded = usedBits + (upgrade.bits - currentI.bits) - budgetBits;
            if (gain <= bestNetGain || bitsNeeded <= 0) continue;
            for (int j = 0; j < kNumBlocks; ++j) {
              if (j == i) continue;
              const BlockOption& currentJ = options[j][r.tables[j]];
              for (int tj = 0; tj < kNumTables; ++tj) {
                const BlockOption& downgrade = options[j][tj];
                if (!downgrade.isValid || tj == r.tables[j]) continue;
                if (currentJ.bits - downgrade.bits < bitsNeeded) continue;
                const float netGain = gain - (downgrade.cost - currentJ.cost);
                if (netGain > bestNetGain) {
                  bestNetGain = netGain;
                  bestI = i; bestTi = ti; bestJ = j; bestTj = tj;
                }
              }
            }
          }
        }
        if (bestI < 0) return false;
        usedBits += (options[bestI][bestTi].bits - options[bestI][r.tables[bestI]].bits)
          + (options[bestJ][bestTj].bits - options[bestJ][r.tables[bestJ]].bits);
        r.tables[bestI] = bestTi;
        r.tables[bestJ] = bestTj;
        return true;
      };

      fillGreedily();
      // Bounded, since each trade strictly lowers the total cost but can be slow to converge
      constexpr int kMaxTrades = 16;
      for (int trade = 0; trade < kMaxTrades && tradeOnce(); ++trade) {
        fillGreedily();
      }

      r.isValid = true;
      r.totalBits = usedBits;
      for (int b = 0; b < kNumBlocks; ++b) {
        r.totalCost += options[b][r.tables[b]].cost;
      }
      return r;
    }
  }

  namespace {
    // The WorstNoiseToMask rule (see allocateSpectralBits)
    // @param isAudible Per block, whether its energy is above the absolute threshold of hearing
    // @param floorTable The table every audible block gets first, or 0 for none
    AllocationResult allocateWorstNoiseToMask(
        const std::array<std::array<BlockOption, kNumTables>, kNumBlocks>& options,
        const std::array<bool, kNumBlocks>& isAudible, int floorTable, int budgetBits) {
      AllocationResult r;
      r.tables.fill(0);
      int usedBits = 0;

      // Floor: lowest frequencies first, since they matter most and the budget may run out
      if (floorTable > 0) {
        for (int b = 0; b < kNumBlocks; ++b) {
          const BlockOption& floor = options[b][floorTable];
          if (!isAudible[b] || !floor.isValid) {
            continue;
          }
          if (usedBits + floor.bits > budgetBits) {
            break;
          }
          usedBits += floor.bits;
          r.tables[b] = floorTable;
        }
      }

      // Refine the worst block, one table step at a time. A block whose next step doesn't fit
      // is done; others may still have cheaper steps that fit
      std::array<bool, kNumBlocks> isDone = {};
      while (true) {
        int worst = -1;
        for (int b = 0; b < kNumBlocks; ++b) {
          if (isAudible[b] && !isDone[b] && (worst < 0 ||
              options[b][r.tables[b]].noiseToMaskDb > options[worst][r.tables[worst]].noiseToMaskDb)) {
            worst = b;
          }
        }
        if (worst < 0) {
          break;
        }
        int next = r.tables[worst] + 1;
        while (next < kNumTables && !options[worst][next].isValid) {
          ++next;
        }
        if (next >= kNumTables) {
          isDone[worst] = true;
          continue;
        }
        const int extraBits = options[worst][next].bits - options[worst][r.tables[worst]].bits;
        if (usedBits + extraBits > budgetBits) {
          isDone[worst] = true;
          continue;
        }
        usedBits += extraBits;
        r.tables[worst] = next;
      }

      r.isValid = true;
      r.totalBits = usedBits;
      // Compared between coding modes: the worst audible block's noise-to-mask ratio
      r.totalCost = -std::numeric_limits<float>::infinity();
      for (int b = 0; b < kNumBlocks; ++b) {
        if (isAudible[b]) {
          r.totalCost = std::max(r.totalCost, options[b][r.tables[b]].noiseToMaskDb);
        }
      }
      return r;
    }

    // A block's noise-to-mask ratio, in dB: the mean, over its frequencies, of each one's
    // quantization noise power over its own threshold power. Comparing frequency by frequency
    // matters because a block's threshold can vary hugely across it: in block 0 (0-172 Hz) the
    // threshold of hearing near 20 Hz is far above the rest, and comparing block totals would let
    // those few frequencies hide audible noise everywhere else in the block
    // @param mantissas The quantized values, or empty for an unencoded block
    float calculateNoiseToMaskDb(const float* spectrum, int start, int size,
        const std::vector<Mantissa>& mantissas, const FloatArray& thresholds) {
      double sumRatio = 0.0;
      for (int i = 0; i < size; ++i) {
        const double decoded = mantissas.empty() ? 0.0 : mantissas[i].scaledValue;
        const double error = spectrum[start + i] - decoded;
        const double threshold = std::max(static_cast<double>(thresholds[start + i]), 1e-6);
        sumRatio += (error * error) / (threshold * threshold);
      }
      return powerRatioToDecibels(static_cast<float>(std::max(sumRatio / size, 1e-12)));
    }
  }

  bool allocateSpectralBits(
      const Atrac3::Atrac3Constants& atracConstants,
      const EncodingConstants& constants,
      const float* spectrum,
      const FloatArray& thresholds,
      const FloatArray& absoluteThresholds,
      int availableBits,
      const BitAllocationOptions& allocationOptions,
      const int* previousTables,
      EncoderFrame::SpectralBlocksArray& result) {
    // Every block's table selector is always written, so reserve those bits up front
    const int budgetBits = availableBits - kSpectralHeaderBits - kNumBlocks * kTableSelectorBits;
    if (budgetBits < 0) {
      return false;
    }
    const std::vector<Mantissa> noMantissas;
    std::vector<Mantissa> mantissas;

    // Audible blocks: any frequency above its absolute threshold of hearing (compared one by one,
    // for the reason given at calculateNoiseToMaskDb)
    std::array<bool, kNumBlocks> isAudible = {};
    for (int b = 0; b < kNumBlocks; ++b) {
      int start = 0, size = 0;
      atracConstants.getSpectralSubbandOffsets(b, start, size);
      for (int i = start; i < start + size && !isAudible[b]; ++i) {
        isAudible[b] = std::fabs(spectrum[i]) > absoluteThresholds[i];
      }
    }

    auto preserveEnergy = [&](int block) {
      return allocationOptions.preserveEnergyFromBlock >= 0 && block >= allocationOptions.preserveEnergyFromBlock;
    };

    const bool useNoiseToMask = allocationOptions.rule == AllocationRule::WorstNoiseToMask;
    const int kNumScaleFactors = static_cast<int>(atracConstants.scaleFactors.size());
    AllocationResult best;
    CodingMode bestMode = CodingMode::VariableLength;
    // The chosen coding mode's options, for the scale factor each chosen table was measured with
    std::array<std::array<BlockOption, kNumTables>, kNumBlocks> bestOptions;
    for (CodingMode mode : {CodingMode::VariableLength, CodingMode::ConstantLength}) {
      // Measure every block and table option for this coding mode
      std::array<std::array<BlockOption, kNumTables>, kNumBlocks> options;
      for (int b = 0; b < kNumBlocks; ++b) {
        int start = 0, size = 0;
        atracConstants.getSpectralSubbandOffsets(b, start, size);
        const int scaleFactorIndex = selectScaleFactorIndex(atracConstants, getAbsMax(spectrum, start, size));
        // Total cost of one option: perceptual error, level error, and any table change
        auto optionCost = [&](int table, const std::vector<Mantissa>& values) {
          float cost = calculatePerceptualErrorCost(spectrum, start, size, values, thresholds);
          const float levelErrorDb = calculateLevelErrorDb(spectrum, start, size, values, thresholds);
          cost += allocationOptions.levelErrorWeight * static_cast<float>(size) * levelErrorDb * levelErrorDb;
          if (previousTables && previousTables[b] != table) {
            cost += allocationOptions.tableChangePenalty * static_cast<float>(size);
          }
          return cost;
        };
        BlockOption& unencoded = options[b][0];
        unencoded.isValid = true;
        unencoded.cost = optionCost(0, noMantissas);
        unencoded.noiseToMaskDb = calculateNoiseToMaskDb(spectrum, start, size, noMantissas, thresholds);
        // Encode this block with one table and scale factor, and measure the result
        auto measureOption = [&](int table, int scaleFactor, BlockOption& o) {
          if (!encodeMantissas(atracConstants, constants, spectrum, start, size,
              mode, scaleFactor, table, mantissas, preserveEnergy(b))) {
            return false;
          }
          o.isValid = true;
          o.scaleFactorIndex = scaleFactor;
          o.bits = kScaleFactorBits;
          for (const Mantissa& m : mantissas) {
            o.bits += m.numBits;
          }
          o.cost = optionCost(table, mantissas);
          o.noiseToMaskDb = calculateNoiseToMaskDb(spectrum, start, size, mantissas, thresholds);
          return true;
        };
        // Better quality by the allocation rule's own measure, or equal quality in fewer bits
        auto isBetter = [&](const BlockOption& candidate, const BlockOption& current) {
          const float candidateError = useNoiseToMask ? candidate.noiseToMaskDb : candidate.cost;
          const float currentError = useNoiseToMask ? current.noiseToMaskDb : current.cost;
          return candidateError < currentError ||
            (candidateError == currentError && candidate.bits < current.bits);
        };
        for (int t = 1; t < kNumTables; ++t) {
          if (mode == CodingMode::ConstantLength && t == 1) {
            continue; // CLC doesn't use table 1
          }
          BlockOption o;
          if (!measureOption(t, scaleFactorIndex, o)) {
            continue;
          }
          // Search larger scale factors, starting from the smallest one that holds the block's peak.
          // A larger one coarsens the quantization, but can round the values more favorably or code
          // them in fewer bits. Keep stepping up while that improves the block, and stop at the first
          // step that doesn't. Smaller scale factors aren't tried: they clip the block's loudest
          // values, and although that can lower the measured noise, on PEAQ it sounded much worse
          // (mean ODG -2.11 against -1.69 with no search)
          if (allocationOptions.searchScaleFactors) {
            BlockOption candidate;
            for (int s = o.scaleFactorIndex + 1; s < kNumScaleFactors; ++s) {
              if (!measureOption(t, s, candidate) || !isBetter(candidate, o)) {
                break;
              }
              o = candidate;
            }
          }
          options[b][t] = o;
        }
      }
      AllocationResult r;
      if (allocationOptions.rule == AllocationRule::WorstNoiseToMask) {
        // The finest table valid in this mode whose constant-length code fits the floor's bits
        int floorTable = 0;
        for (int t = 1; t < kNumTables; ++t) {
          const bool isValidInMode = !(mode == CodingMode::ConstantLength && t == 1);
          if (isValidInMode && atracConstants.constantLengthNumBits[t] <= allocationOptions.floorBitsPerValue) {
            floorTable = t;
          }
        }
        r = allocateWorstNoiseToMask(options, isAudible, floorTable, budgetBits);
      } else {
        r = allocateForOptions(options, budgetBits);
      }
      if (r.isValid && (!best.isValid || r.totalCost < best.totalCost ||
          (r.totalCost == best.totalCost && r.totalBits < best.totalBits))) {
        best = r;
        bestMode = mode;
        bestOptions = options;
      }
    }
    if (!best.isValid) {
      return false;
    }

    // Trim trailing unencoded blocks (keeping at least one), then encode the chosen tables
    int numBlocks = kNumBlocks;
    while (numBlocks > 1 && best.tables[numBlocks - 1] == 0) {
      --numBlocks;
    }
    result.codingMode = bestMode;
    result.blocks.assign(numBlocks, EncoderFrame::SpectralBlock());
    for (int b = 0; b < numBlocks; ++b) {
      EncoderFrame::SpectralBlock& block = result.blocks[b];
      atracConstants.getSpectralSubbandOffsets(b, block.bfuStartFrequency, block.bfuNumFrequencies);
      block.tableSelector = best.tables[b];
      if (block.tableSelector == 0) {
        block.scaleFactorIndex = 0;
        block.values.clear();
        continue;
      }
      block.scaleFactorIndex = bestOptions[b][block.tableSelector].scaleFactorIndex;
      if (!encodeMantissas(atracConstants, constants, spectrum,
          block.bfuStartFrequency, block.bfuNumFrequencies,
          bestMode, block.scaleFactorIndex, block.tableSelector, block.values, preserveEnergy(b))) {
        return false;
      }
    }
    return true;
  }

} // namespace
