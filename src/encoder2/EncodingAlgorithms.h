#pragma once

#include "EncoderFrame.h"
#include "atrac/AtracConstants.h"
#include "CodingTable.h"

namespace EncodingAlgorithms {

  class EncodingConstants {
  public:
    // @param referenceSplDb The assumed loudness, in dB SPL, of a full-scale (0 dBFS) signal,
    //   used to place the threshold of hearing relative to the spectrum's amplitudes
    EncodingConstants(const Atrac3::Atrac3Constants& constants, float referenceSplDb = 96.0f);

    std::vector<HuffmanCodingTable> vlcTables;
    std::vector<ConstantLengthCodingTable> clcTables;
    VlcTable1IndirectCoding vlcIndirection;

    // Absolute threshold of hearing for each of the 1024 spectrum frequencies, expressed as a
    // spectrum amplitude (the same units as the encoder's spectrum values). The encoder's
    // QMF/window/MDCT chain is calibrated so that a sine of amplitude A (in signed 16-bit sample
    // units) produces a spectrum peak of about A, so a full-scale amplitude is 32768.
    FloatArray spectrumHearingThresholds;
  };

  using Mantissa = EncoderFrame::Mantissa;
  using CodingMode = EncoderFrame::CodingMode;

  // Calculate the maximum absolute value for a range of values
  float getAbsMax(const float* values, int startOffset, int numValues);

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

  // Perceptual cost of a block of spectrum quantization error: the sum, over each frequency, of
  // the squared number of decibels the error exceeds the threshold of hearing (0 when below it).
  // This mirrors the evaluation tool's metric, which is the RMS of per-frequency dB above threshold.
  // @param spectrum The source spectrum (1024 values)
  // @param mantissas The quantized values for this block, or empty for an unencoded block
  // @param hearingThresholds Per-frequency hearing thresholds in spectrum units (1024 values)
  float calculatePerceptualErrorCost(
    const float* spectrum, int startOffset, int numValues,
    const std::vector<Mantissa>& mantissas,
    const FloatArray& hearingThresholds);

  // Perceptual bit allocation for the spectral blocks (BFUs) of one frame. For each block and
  // quantization table, this measures the bit cost and the perceptual error (see
  // calculatePerceptualErrorCost), then:
  // - starts every block unencoded (table 0)
  // - repeatedly upgrades the block whose table change gives the most perceptual error reduction
  //   per extra bit, while the bit budget allows
  // - then tries trading bits: downgrading one block to fund a more valuable upgrade elsewhere,
  //   refilling any freed bits, until neither step improves the total
  // Both VLC and CLC coding modes are tried (CLC skips table 1), and the better result is kept.
  // Trailing unencoded blocks are trimmed to save their table selector bits.
  // @param spectrum The 1024-value spectrum to encode
  // @param availableBits Bits available for the spectral blocks array, including its 5-bit block
  //   count and 1-bit coding mode headers
  // @param result Set with the coding mode and encoded blocks
  // @return false if even an all-unencoded block array doesn't fit, or encoding fails
  bool allocateSpectralBits(
    const Atrac3::Atrac3Constants& atracConstants,
    const EncodingConstants& constants,
    const float* spectrum,
    int availableBits,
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
