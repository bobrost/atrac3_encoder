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
  };

  // Time-varying masking thresholds: for each channel and each short analysis hop (10 ms by
  // default), the higher of the absolute threshold of hearing and the simultaneous masking
  // threshold produced by the signal itself.
  //
  // Each hop is analyzed with a Hann-windowed FFT centered on its center sample:
  // - Bin powers are summed into narrow critical bands (half a Bark wide by default)
  // - Each band's tonality is estimated from its spectral flatness (tones mask less than noise)
  // - Band energies spread to neighboring bands with the Schroeder spreading function
  //   (normalized, so a flat spectrum spreads to itself unchanged)
  // - Each band's threshold sits below its spread energy by a tonality-dependent offset
  //   (Johnston: 14.5 + bark dB below a tonal masker, 5.5 dB below a noise masker)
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
    };

    // The share of one band's threshold that an output frequency receives
    struct BandShare {
      int band;
      float fraction;
    };

    // Compute all hops for one channel that have enough input available
    void processAvailableInput(ChannelState& channel);
    // Compute the thresholds for one analysis window
    // @param windowSamples fftSize input samples, centered on the hop center
    // @param outThresholdsDbSpl Result, one value per point of the frequency grid, in dB SPL
    void computeHopThresholds(const float* windowSamples, FloatArray& outThresholdsDbSpl);

    Options _options;
    int _hopSize;
    bool _isStreamEnded = false;
    std::array<ChannelState, kNumChannels> _channels;

    // Lookup tables
    FloatArray _window;
    // Normalizes FFT bin magnitudes so a sine of amplitude A reads as A at its peak bin
    float _windowGain = 1.0f;
    // Equivalent noise bandwidth of the window, in FFT bins
    float _equivalentNoiseBandwidthBins = 1.0f;
    int _numFftBins = 0;
    int _numBands = 0;
    // Analysis band of each FFT bin
    std::vector<int> _fftBinBand;
    // Range of FFT bins in each band (empty if firstFftBin >= endFftBin)
    std::vector<int> _bandFirstFftBin, _bandEndFftBin;
    // Center of each band, in Bark
    FloatArray _bandCenterBark;
    // Linear spreading gain from masker band j to maskee band i, at [i * numBands + j]
    FloatArray _spreading;
    // Band shares for output k are _outputShares[_outputShareStart[k] .. _outputShareStart[k + 1])
    std::vector<BandShare> _outputShares;
    std::vector<int> _outputShareStart;

    // Scratch buffers for the analysis
    FloatArray _fftReal, _fftImag, _binIntensity, _bandEnergy, _bandTonality, _bandThreshold;
  };

} // namespace
