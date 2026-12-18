#pragma once

#include "util/ArrayUtil.h"

// Note: dB SPL (decibels sound pressure level) is logarithmic loudness relative to the
// lowest human hearing threshold (0 dB SPL = 20 micropascals sound pressure).

namespace Psychoacoustics {

  // Given the loudness of an error/noise signal at one frequency (e.g. the magnitude of the
  // complex difference between a lossless source spectrum and a lossy encoded spectrum, already
  // converted to dB SPL), calculate how far above the threshold of hearing it is. This is NOT the
  // same as the dB gap between the source and encoded amplitudes (dB values don't subtract like
  // that) — it must be computed from the actual error signal's own magnitude.
  // @param errorSignalDbSpl Loudness, in dB SPL, of the error/noise signal at this frequency
  // @param perceptualThresholdDbSpl The current-time threshold of hearing for this frequency, in dB SPL
  // @return Decibels the error signal exceeds the threshold of hearing (non-negative; 0 means imperceptible)
  float perceptualErrorAboveThresholdDb(float errorSignalDbSpl, float perceptualThresholdDbSpl);

  // Calculate the perceptual error per frequency in decibels, for a windowed moment in time
  // @param numFrequencies How many frequencies will be used in the calculations. Each array must be this size.
  // @param errorSignalsDbSpl Loudness, in dB SPL, of the error/noise signal at each frequency
  // @param perceptualThresholdsDbSpl The current-time perceptual threshold of hearing at each frequency in dB SPL
  // @param outPerceptualErrorDb The resulting per-frequency perceptual error in decibels (non-negative value)
  void perceptualErrorAboveThresholdDb(int numFrequencies,
    const float* errorSignalsDbSpl,
    const float* perceptualThresholdsDbSpl,
    float* outPerceptualErrorDb);

  // Calculate the signal-to-mask ratio (SMR) at one frequency: how far above (positive) or below
  // (negative) the masking threshold the signal itself sits. Unlike perceptualErrorAboveThresholdDb,
  // this compares the signal directly to the threshold, not an error/noise signal, and it's a
  // genuine dB subtraction (not an approximation): SMR is defined as a power *ratio*
  // (signalPower / maskingThresholdPower), and dB(A/B) == dB(A) - dB(B) always holds for ratios,
  // even though the same shortcut is invalid for differences (dB(A-B) != dB(A) - dB(B)).
  // @param signalLevelDbSpl Loudness of the signal at this frequency, in dB SPL
  // @param maskingThresholdDbSpl The current masking threshold at this frequency, in dB SPL
  //   (e.g. the absolute threshold of hearing today; a dynamic simultaneous-masking curve later -
  //   this function doesn't care which, as long as it's expressed in dB SPL)
  // @return Decibels the signal is above the masking threshold (negative if below; 0 means the
  //   signal sits exactly at the threshold)
  float signalToMaskRatioDb(float signalLevelDbSpl, float maskingThresholdDbSpl);

  // Calculate the signal-to-mask ratio per frequency, for a windowed moment in time
  // @param numFrequencies How many frequencies will be used in the calculations. Each array must be this size.
  // @param signalLevelsDbSpl Loudness of the signal at each frequency, in dB SPL
  // @param maskingThresholdsDbSpl The current masking threshold at each frequency, in dB SPL
  // @param outSignalToMaskRatioDb The resulting per-frequency signal-to-mask ratio in decibels
  void signalToMaskRatioDb(int numFrequencies,
    const float* signalLevelsDbSpl,
    const float* maskingThresholdsDbSpl,
    float* outSignalToMaskRatioDb);

  // Terhardt's approximation of the absolute threshold of hearing (the quietest a pure tone
  // at a given frequency can be while still audible to an average human listener), in dB SPL.
  // Valid roughly over the audible range (20 Hz - 20 kHz); values outside that range are
  // extrapolated from the same formula and become large.
  // @param frequencyHz Frequency in Hz
  // @return Threshold of hearing, in dB SPL
  float getAbsoluteThresholdOfHearingDbSpl(float frequencyHz);

  // Build a lookup table giving the center frequency, in Hz, represented by each bin of a
  // real-signal FFT of the given size.
  // @param sampleRate Audio sample rate in Hz
  // @param fftSize Number of (real) samples in the FFT window
  // @return Array of size (fftSize/2 + 1), the frequency in Hz of each FFT bin
  FloatArray generateFftFrequencyLookupTable(int sampleRate, int fftSize);

  // Build a lookup table giving the absolute threshold of hearing for each bin of a real-signal
  // FFT, expressed in dB SPL.
  // @param sampleRate Audio sample rate in Hz
  // @param fftSize Number of (real) samples in the FFT window
  // @return Array of size (fftSize/2 + 1), the threshold of hearing in dB SPL for each FFT bin
  FloatArray generateATHTableDbSpl(int sampleRate, int fftSize);

}
