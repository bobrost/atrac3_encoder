#pragma once

#include "psychoacoustics/PsychoacousticModel.h"
#include <array>
#include <deque>
#include <vector>

namespace Psychoacoustics {

  // Analysis settings for DynamicMaskingModel
  struct DynamicMaskingModelOptions {
    // Time between successive threshold hops, in seconds (rounded to whole samples)
    float hopSeconds = 0.010f;
    // Analysis FFT size, in samples (power of 2). 1024 at 44.1 kHz is a 23 ms window with
    // 43 Hz resolution, which is finer than the critical bands at all frequencies
    int fftSize = 1024;
    // Width of each analysis band, in Bark
    float bandWidthBark = 0.5f;
    // Post-masking (forward masking): after a sound, its masking threshold falls at this rate
    // rather than vanishing at once. Forward masking fades over roughly 100-200 ms, from the
    // simultaneous masking level to the threshold in quiet; 0.3 dB/ms covers 60 dB in 200 ms.
    // 0 disables post-masking.
    float postMaskingDecayDbPerMs = 0.3f;
    // Minimum signal-to-mask ratio at low frequencies: a band's threshold stays at least this far
    // below the band's own energy, however much energy spreads into it from louder bands nearby.
    // Like the per-partition minimum SNR of MPEG-1 psychoacoustic model 2, this guards the bass,
    // where the 43 Hz FFT bins are coarse against the critical bands and level changes are
    // heard as flutter. It applies fully up to minSignalToMaskFullBark, tapering linearly to 0
    // at minSignalToMaskEndBark.
    float minSignalToMaskDb = 20.0f;
    float minSignalToMaskFullBark = 3.0f;
    float minSignalToMaskEndBark = 8.0f;
    // Level-dependent upward spreading (Terhardt): a louder masker spreads further up in
    // frequency. The slope above each masker becomes -24 - 230/f + 0.2 L dB/Bark (f in Hz, L the
    // masker band's level in dB SPL, at most 0) in place of the fixed spreading function's
    // asymptotic -10 dB/Bark, so it's shallower for loud maskers and steeper for quiet ones
    bool useLevelDependentSpreading = false;
  };

  // Time-varying masking thresholds: for each channel and each short analysis hop (10 ms by
  // default), the higher of the absolute threshold of hearing and the simultaneous masking
  // threshold produced by the signal itself.
  //
  // Each hop is analyzed with a Hann-windowed FFT centered on its center sample:
  // - Bin powers are collected into narrow critical bands (MaskingBand, half a Bark wide by
  //   default), each bin split between bands by how much of its frequency range each covers
  // - Each band's tonality is estimated from its spectral flatness (tones mask less than noise)
  // - Band energies spread to neighboring bands with the Schroeder spreading function
  //   (normalized, so a flat spectrum spreads to itself unchanged)
  // - Each band's threshold sits below its spread energy by a tonality-dependent offset
  //   (Johnston: 14.5 + bark dB below a tonal masker, 5.5 dB below a noise masker)
  // - Optionally, louder maskers spread further upward (level-dependent spreading)
  // - Each low band's threshold is capped at minSignalToMaskDb below its own energy
  // - Post-masking: each band's threshold rises at once with new energy, then falls by at most
  //   postMaskingDecayDbPerMs (linear in dB over time) until new energy raises it again
  // - Each output frequency bin gets the share of the band thresholds that its bandwidth
  //   covers (masked noise spreads across the band), floored at the absolute threshold
  //
  // The thresholds for a span of input are the per-frequency minimum across the hops centered
  // within it, so the span's quietest moment decides (avoiding audible pre-echo before a sudden
  // attack). A span with no hops, such as one past the end of the input, gets the absolute
  // threshold of hearing.
  class DynamicMaskingModel : public IPsychoacousticModel {
  public:
    using Options = DynamicMaskingModelOptions;

    // See IPsychoacousticModel's constructor
    // @param options Analysis settings
    DynamicMaskingModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid,
      const Options& options = Options());

    const char* getName() const override { return "dynamic masking"; }
    // The channels are currently analyzed independently; taking both here leaves room for
    // cross-channel (stereo) masking later
    void processStereoInput(const float* left, const float* right, size_t numSamples) override;
    void processStreamEnd() override;
    bool isReadyThrough(int64_t endSample) const override;
    FloatArrayPtr getThresholdsDbSpl(int channel, int64_t startSample, int64_t endSample) const override;
    void discardBefore(int channel, int64_t sample) override;

    int getHopSizeSamples() const { return _hopSize; }

  private:
    struct Hop {
      // Absolute input sample index at the center of the hop's analysis window
      int64_t centerSample = 0;
      // Threshold in dB SPL at each point of the frequency grid
      FloatArrayPtr thresholdsDbSpl;
    };

    struct ChannelState {
      // Input samples not yet fully analyzed. input[0] is absolute sample inputStartSample
      FloatArray input;
      int64_t inputStartSample = 0;
      // Index of the next hop to compute (its center is nextHopIndex * hopSize)
      int64_t nextHopIndex = 0;
      // Computed hops not yet discarded, oldest first
      std::deque<Hop> hops;
      // Each band's threshold at the previous hop (intensity), for post-masking
      FloatArray previousBandThreshold;
    };

    // One analysis band: a slice of the spectrum (half a Bark wide by default) in which the model
    // measures the signal's energy and computes one masking threshold. Its fields are fixed once
    // the model is built; what changes from hop to hop is in BandAnalysis.
    struct MaskingBand {
      // Frequency range [lowHz, highHz), and its center in Hz and in Bark
      float lowHz = 0.0f;
      float highHz = 0.0f;
      float centerHz = 0.0f;
      float centerBark = 0.0f;
      // The FFT bins whose frequency ranges overlap this band. Bin firstFftBin + i contributes
      // fftBinFractions[i] of its power: the fraction of its range that falls inside the band
      int firstFftBin = 0;
      std::vector<float> fftBinFractions;
      // Linear spreading gain from each masker band j (by index) into this band. The gains sum to
      // 1, so a flat spectrum spreads to itself unchanged
      std::vector<float> spreadingFrom;
      // The most this band's threshold may be, as a fraction of its own energy: the low-frequency
      // minimum signal-to-mask ratio, or 1 where it doesn't apply (no cap at all)
      float maxThresholdRatio = 1.0f;
      // The output frequencies this band's threshold covers. Output firstOutput + i receives
      // outputFractions[i] of it: the fraction of the band that output's range overlaps
      int firstOutput = 0;
      std::vector<float> outputFractions;
    };

    // One band's measurements for the hop being analyzed
    struct BandAnalysis {
      // Signal intensity in the band (squared amplitude units)
      float energy = 0.0f;
      // 0 for a noise-like band, 1 for a tonal one
      float tonality = 0.0f;
      // Level-dependent spreading only: how this band's upward spreading changes per band of
      // distance, relative to the fixed spreading function, as an intensity factor
      float upwardSpreadingStep = 1.0f;
      // Masking threshold (intensity)
      float threshold = 0.0f;
    };

    // Build the bands and their lookup tables, once
    void buildBands();

    // Compute all hops for one channel that have enough input available
    void processAvailableInput(ChannelState& channel);

    // Compute the thresholds for one analysis window, in steps (see the class comment)
    // @param channel The channel's state (its post-masking is updated)
    // @param windowSamples fftSize input samples, centered on the hop center
    // @param outThresholdsDbSpl Result, one value per point of the frequency grid, in dB SPL
    void computeHopThresholds(ChannelState& channel, const float* windowSamples, FloatArray& outThresholdsDbSpl);
    void measureBinIntensities(const float* windowSamples);
    void measureBandEnergies();
    void measureBandTonality();
    void computeLevelDependentSpreading();
    void spreadAndOffsetThresholds();
    void applyMinimumSignalToMask();
    void applyPostMasking(ChannelState& channel);
    void writeOutputThresholds(FloatArray& outThresholdsDbSpl);

    Options _options;
    int _hopSize;
    // Factor (intensity) by which a band's threshold may fall from one hop to the next
    float _postMaskingDecayPerHop = 0.0f;
    bool _isStreamEnded = false;
    std::array<ChannelState, kNumChannels> _channels;

    // Analysis window: a periodic Hann window
    FloatArray _window;
    // Normalizes FFT bin magnitudes so a sine of amplitude A reads as A at its peak bin
    float _windowGain = 1.0f;
    // Equivalent noise bandwidth of the window, in FFT bins
    float _equivalentNoiseBandwidthBins = 1.0f;
    // FFT bins from 0 Hz to Nyquist inclusive
    int _numFftBins = 0;
    std::vector<MaskingBand> _bands;

    // Scratch buffers for the hop being analyzed
    FloatArray _fftReal, _fftImag, _binIntensity, _outputIntensity;
    std::vector<BandAnalysis> _analysis;
  };

} // namespace
