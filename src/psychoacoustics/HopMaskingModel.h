#pragma once

#include "psychoacoustics/PsychoacousticModel.h"
#include <array>
#include <deque>

namespace Psychoacoustics {

  // The streaming half of a masking model that analyzes the input in short hops: it buffers each
  // channel's input, asks the subclass for the thresholds of one analysis window per hop, and
  // answers threshold queries from the hops it keeps.
  //
  // Hop h is centered on input sample h * hopSize, and its window holds the windowSize samples
  // around that center (the input is padded with silence before the start and after the end).
  // The thresholds for a span of input are the per-frequency minimum across the hops centered
  // within it, so the span's quietest moment decides (avoiding audible pre-echo before a sudden
  // attack). A span with no hops, such as one past the end of the input, gets the absolute
  // threshold of hearing.
  class HopMaskingModel : public IPsychoacousticModel {
  public:
    // The channels are analyzed independently; taking both here leaves room for cross-channel
    // (stereo) masking later
    void processStereoInput(const float* left, const float* right, size_t numSamples) override;
    void processStreamEnd() override;
    bool isReadyThrough(int64_t endSample) const override;
    FloatArrayPtr getThresholdsDbSpl(int channel, int64_t startSample, int64_t endSample) const override;
    void discardBefore(int channel, int64_t sample) override;

    int getHopSizeSamples() const { return _hopSize; }

  protected:
    // See IPsychoacousticModel's constructor
    // @param windowSize Number of input samples each hop analyzes (even)
    // @param hopSize Number of samples between hop centers
    HopMaskingModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid,
      int windowSize,
      int hopSize);

    // Compute one hop's thresholds. Hops of a channel arrive in order, so a subclass may carry
    // state from one hop to the next (such as post-masking)
    // @param channel Channel index
    // @param windowSamples windowSize input samples, centered on the hop center
    // @param outThresholdsDbSpl Result, one value per point of the frequency grid, in dB SPL
    virtual void computeHopThresholds(int channel, const float* windowSamples, FloatArray& outThresholdsDbSpl) = 0;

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

    // Compute all hops for one channel that have enough input available
    void processAvailableInput(int channelIndex);

    int _windowSize;
    int _hopSize;
    bool _isStreamEnded = false;
    std::array<ChannelState, kNumChannels> _channels;
  };

} // namespace
