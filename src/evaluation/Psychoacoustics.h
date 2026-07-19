#pragma once

#include "util/ArrayUtil.h"

// Note: dB SPL (decibels sound pressure level) is logarithmic loudness relative to the
// lowest human hearing threshold (0 dB SPL = 20 micropascals sound pressure).

namespace Psychoacoustics {

  // Calculate a single-frequency error, in absolute decibels above the current threshold of hearing at that frequency.
  // @param targetGainDbSpl The lossless target signal's amplitude in dB SPL
  // @param encodedGainDbSpl The lossy encoded signal's amplitude in dB SPL, whose error to measure
  // @param perceptualThresholdDbSpl The current-time threshold of hearing for that frequency in dB SPL
  // @return Decibels of perceptual error (positive value. 0 means imperceptible)
  float calculatePerceptualErrorDb(float targetGainDbSpl, float encodedGainDbSpl, float perceptualThresholdDbSpl);

  // Calculate the perceptual error per frequency in decibels, for a windowed moment in time
  // @param numFrequencies How many frequencies will be used in the calculations. Each array must be this size.
  // @param targetGainsDbSpl The per-frequency amplitudes for the lossless source signal in dB SPL 
  // @param encodedGainsDbSpl The per-frequency amplitudes for the lossy encoded signal in dB SPL
  // @param perceptualThresholdsDbSpl The current-time perceptual threshold of hearing at each frequency in dB SPL
  // @param outPerceptualErrorDb The resulting per-frequency perceptual error in decibels (non-negative value)
  void calculatePerceptualErrorDb(int numFrequencies,
    const float* targetGainsDbSpl,
    const float* encodedGainsDbSpl,
    const float* perceptualThresholdsDbSpl,
    float* outPerceptualErrorDb);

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
  // @return Array of size (fftSize/2 + 1), the threshold of hearing in dBFS for each FFT bin
  FloatArray generateATHTableDbSpl(int sampleRate, int fftSize);

  // Build a lookup table for absolute threshold of hearing for each bin of a real-signal FFT,
  // expressed in dBFS (decibels relative to a full-scale signal) rather than dB SPL, so it
  // can be compared directly against FFT bin amplitudes measured relative to full scale.
  // @param sampleRate Audio sample rate in Hz
  // @param fftSize Number of (real) samples in the FFT window
  // @param referenceSplDb The assumed loudness, in dB SPL, of a 0 dBFS (full-scale) signal.
  //   96 dB SPL is a common assumption for calibrated 16-bit playback.
  // @return Array of size (fftSize/2 + 1), the threshold of hearing in dBFS for each FFT bin
  FloatArray generateATHTableDbFS(int sampleRate, int fftSize, float referenceFullScaleDbSpl);


}
