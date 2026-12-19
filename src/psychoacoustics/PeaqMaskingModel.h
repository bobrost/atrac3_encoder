#pragma once

#include "psychoacoustics/HopMaskingModel.h"
#include <array>
#include <vector>

namespace Psychoacoustics {

  // Masking thresholds computed the way PEAQ's FFT ear model computes its mask pattern (ITU-R
  // BS.1387-1 "basic version"; see P. Kabal, "An Examination and Interpretation of ITU-R BS.1387",
  // 2003). It's meant for evaluation: a fixed, published recipe that no encoder in this project is
  // tuned against, so an encoder can't score well merely by agreeing with its own model.
  //
  // For each hop (a 2048-sample Hann window every 512 samples):
  // - Each FFT bin's power is weighted by the outer and middle ear's frequency response
  // - Bin powers are collected into quarter-Bark bands from 80 Hz to 18 kHz (109 bands, on PEAQ's
  //   Bark scale), each bin split between bands by how much of its range each covers
  // - Internal ear noise is added to each band, which is what sets the threshold in quiet
  // - Each band's energy spreads to the others: falling 27 dB per Bark below it, and
  //   24 + 230/f - 0.2 L dB per Bark above it (so loud maskers reach further up). The spread
  //   contributions add with an exponent of 0.4, which makes several maskers together mask
  //   more than their energy sum
  // - Time spreading: each band's excitation decays from one hop to the next with a time
  //   constant of 30 ms at 100 Hz, shortening to 8 ms at high frequencies (forward masking)
  // - The mask is the excitation lowered by 3 dB up to 12 Bark (counted from the lowest band),
  //   and by 0.25 dB per Bark above that. Unlike the encoder's model, there's no separate offset
  //   for tonal maskers
  // - Each output frequency gets its share of the band masks it overlaps, with the ear weighting
  //   undone, in dB SPL. Outside 80 Hz to 18 kHz, the absolute threshold of hearing applies
  //
  // PEAQ itself assumes 48 kHz audio and a full-scale sine at 92 dB SPL; this model uses the
  // given sample rate and calibration instead.
  class PeaqMaskingModel : public HopMaskingModel {
  public:
    static constexpr int kFftSize = 2048;
    static constexpr int kHopSize = 512;

    // See IPsychoacousticModel's constructor
    PeaqMaskingModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid);

    const char* getName() const override { return "PEAQ-style masking"; }

  protected:
    void computeHopThresholds(int channel, const float* windowSamples, FloatArray& outThresholdsDbSpl) override;

  private:
    // One quarter-Bark band, fixed once the model is built
    struct Band {
      float lowHz = 0.0f;
      float highHz = 0.0f;
      float centerHz = 0.0f;
      // FFT bins overlapping the band: bin firstFftBin + i contributes fftBinFractions[i] of its power
      int firstFftBin = 0;
      std::vector<float> fftBinFractions;
      // Internal ear noise added to the band (SPL power units, 1 = 0 dB SPL)
      float internalNoise = 0.0f;
      // Factor by which the band's time-spread excitation decays per hop
      float timeDecayPerHop = 0.0f;
      // Mask offset as a power ratio (the mask is excitation / maskOffset)
      float maskOffset = 1.0f;
      // Normalizes the spread excitation, so a flat 0 dB spectrum spreads to itself
      float spreadNormalization = 1.0f;
      // The output frequencies this band's mask covers: output firstOutput + i receives
      // outputFractions[i] of it
      int firstOutput = 0;
      std::vector<float> outputFractions;
    };

    void buildBands();
    // Spread band energies (with internal noise added) to excitations, for one hop
    // @param energies Per band, in SPL power units
    // @param outExcitation Per band, in SPL power units
    void spreadEnergies(const std::vector<float>& energies, std::vector<float>& outExcitation) const;

    std::vector<Band> _bands;
    // The ear's frequency weighting (power ratio) at each FFT bin and at each output frequency
    FloatArray _fftBinWeight;
    FloatArray _outputWeight;
    // Analysis window and the scale from FFT bin power to SPL power units
    FloatArray _window;
    float _binPowerToSplPower = 1.0f;
    // Each channel's time-spread excitation at the previous hop
    std::array<std::vector<float>, kNumChannels> _previousExcitation;

    // Scratch buffers
    FloatArray _fftReal, _fftImag, _outputPower;
    std::vector<float> _bandEnergy, _excitation;
  };

} // namespace
