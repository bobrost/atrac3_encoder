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

  // Select the lowest scale factor index that will fully encompass the given maximum absolute value
  int selectScaleFactorIndex(const Atrac3::Atrac3Constants& constants, float maxAbsValue);

  // Energy-preserving rounding (after atracdenc): nudge a block's rounded mantissas so the block's
  // quantized energy stays close to the original's. Coarse quantization rounds many small values
  // to zero, losing energy, which is heard as dullness, holes in the spectrum, and level that
  // wobbles from frame to frame. Values close to halfway between two mantissas (within 0.25) are
  // the candidates, closest to halfway first: if the block came out too quiet, a candidate that
  // rounded toward zero rounds away from it instead, and if too loud, the reverse, as long as each
  // change brings the energy closer. Each value still moves by at most one step from its true value.
  // @param targets Each value in mantissa units (before rounding)
  // @param quantized Each value's rounded mantissa, adjusted in place
  // @param maxMagnitude Largest mantissa magnitude the table can code
  void preserveQuantizedEnergy(const float* targets, int* quantized, int numValues, int maxMagnitude);

  // Quantize and encode one block's values with the given scale factor and table: each value is
  // rounded to the nearest mantissa the table can code, optionally adjusted to preserve the
  // block's energy (see preserveQuantizedEnergy)
  // TODO: return a shared_ptr buffer, or null if error
  bool encodeMantissas(
    const Atrac3::Atrac3Constants& atracConstants,
    const EncodingConstants& constants,
    const float* values, int startOffset, int numValues,
    CodingMode codingMode,
    int scaleFactorIndex,
    int codingTableIndex,
    std::vector<Mantissa>& result,
    bool preserveEnergy = false);

  // Perceptual cost of a block of spectrum quantization error: the sum, over each frequency, of
  // the squared number of decibels the error exceeds the threshold of hearing (0 when below it).
  // This mirrors the evaluation tool's metric, which is the RMS of per-frequency dB above threshold.
  // @param spectrum The source spectrum (1024 values)
  // @param mantissas The quantized values for this block, or empty for an unencoded block
  // @param hearingThresholds Per-frequency perceptual thresholds in spectrum amplitude units (1024 values)
  float calculatePerceptualErrorCost(
    const float* spectrum, int startOffset, int numValues,
    const std::vector<Mantissa>& mantissas,
    const FloatArray& hearingThresholds);

  // How far a block's decoded level strays from the source's, in dB: the absolute difference
  // between the decoded and source energies, capped at how far the source sits above its threshold
  // (so removing a block entirely costs its audible level, and an inaudible block costs nothing).
  // Level changes from frame to frame are heard as flutter even when the error itself is masked.
  // @param mantissas The quantized values for this block, or empty for an unencoded block
  float calculateLevelErrorDb(
    const float* spectrum, int startOffset, int numValues,
    const std::vector<Mantissa>& mantissas,
    const FloatArray& thresholds);

  // How allocateSpectralBits spends the frame's bits
  enum class AllocationRule {
    // Minimize the total perceptual error: the sum, over every frequency, of the squared dB its
    // error exceeds the threshold (plus the level error and table change costs). Noise below the
    // threshold costs nothing, so this pushes noise up to the threshold everywhere
    SumOfSquares,
    // Give every audible block a floor precision first, then repeatedly refine the block whose
    // noise-to-mask ratio is worst, as AAC and MP3 encoders do: excess noise is spread evenly,
    // and leftover bits push noise further below the threshold
    WorstNoiseToMask,
  };

  // Settings for allocateSpectralBits
  struct BitAllocationOptions {
    // WorstNoiseToMask by default: on PEAQ it beat SumOfSquares by about 0.1 on average
    AllocationRule rule = AllocationRule::WorstNoiseToMask;
    // WorstNoiseToMask only: the floor precision every audible block gets before the rest is
    // allocated, in bits per value. It selects the finest table whose constant-length code uses at
    // most this many bits per value: 2 is table 1 (-1, 0, +1), 3 is table 3, 4 is table 5,
    // 5 is table 6, 6 is table 7. Variable-length coding of the same table usually costs less.
    // 0 means no floor
    int floorBitsPerValue = 2;
    // Weight of a block's level error (calculateLevelErrorDb) in its cost: each block adds
    // weight * numValues * levelErrorDb^2, comparable to the perceptual error cost's per-value dB^2
    float levelErrorWeight = 1.0f;
    // Cost added when a block's table differs from the previous frame's, per value in the block
    // (in the same dB^2 units), so near-equal choices don't flip from frame to frame. Off by
    // default: on the benchmark it didn't reduce flutter, and slightly raised the error
    float tableChangePenalty = 0.0f;
    // Energy-preserving rounding (see preserveQuantizedEnergy) for this block and every block
    // above it; -1 rounds every block to the nearest mantissa. On by default for every block: on
    // PEAQ it beat both plain rounding and atracdenc's choice of block 19 (about 4.8 kHz) up
    int preserveEnergyFromBlock = 0;
    // For each block and table, try larger scale factors than the smallest that holds the block's
    // peak, while each step up measures better
    bool searchScaleFactors = true;
  };

  // Perceptual bit allocation for the spectral blocks (BFUs) of one frame. For each block and
  // quantization table, this measures the bit cost and the perceptual error, then allocates by
  // the options' rule.
  //
  // WorstNoiseToMask: a block is audible when any of its frequencies is above the absolute
  // threshold of hearing (not the masking threshold, so a masking model error can't switch it off).
  // - every audible block gets the floor table, lowest frequency first, while the budget allows
  // - then the audible block with the highest noise-to-mask ratio (the mean over its frequencies
  //   of noise power over threshold power) moves to its next finer table, repeatedly, while
  //   upgrades fit
  // The coding mode with the lower worst noise-to-mask ratio is kept.
  //
  // SumOfSquares (see calculatePerceptualErrorCost):
  // - starts every block unencoded (table 0)
  // - repeatedly upgrades the block whose table change gives the most perceptual error reduction
  //   per extra bit, while the bit budget allows
  // - then tries trading bits: downgrading one block to fund a more valuable upgrade elsewhere,
  //   refilling any freed bits, until neither step improves the total
  // Each option's cost also includes its level error and, if the previous frame's tables are
  // given, a penalty for changing tables (see BitAllocationOptions).
  // Both VLC and CLC coding modes are tried (CLC skips table 1), and the better result is kept.
  // Trailing unencoded blocks are trimmed to save their table selector bits.
  // @param spectrum The 1024-value spectrum to encode
  // @param thresholds Per-frequency perceptual thresholds in spectrum amplitude units (1024 values),
  //   from a psychoacoustic model
  // @param absoluteThresholds The absolute threshold of hearing in spectrum amplitude units (1024
  //   values), which decides which blocks are audible for the WorstNoiseToMask rule
  // @param availableBits Bits available for the spectral blocks array, including its 5-bit block
  //   count and 1-bit coding mode headers
  // @param options Cost weights
  // @param previousTables Each of the 32 blocks' table in the previous frame of this channel
  //   (0 for blocks it didn't include), or null for the first frame
  // @param result Set with the coding mode and encoded blocks
  // @return false if even an all-unencoded block array doesn't fit, or encoding fails
  bool allocateSpectralBits(
    const Atrac3::Atrac3Constants& atracConstants,
    const EncodingConstants& constants,
    const float* spectrum,
    const FloatArray& thresholds,
    const FloatArray& absoluteThresholds,
    int availableBits,
    const BitAllocationOptions& options,
    const int* previousTables,
    EncoderFrame::SpectralBlocksArray& result);

  // Subtract the quantized and scaled mantissa values from the given spectrum, in-place
  // @param mantissas The mantissa values to subtract
  // @param spectrum The spectrum to modify in place
  // @param startOffset Beginning of the frequency range to modify
  // @param numValues Size of the frequency range, must match mantissas.size()
  bool subtractMantissasFromSpectrum(
    const std::vector<Mantissa>& mantissas,
    float* spectrum, int startOffset, int numValues);

} // namespace
