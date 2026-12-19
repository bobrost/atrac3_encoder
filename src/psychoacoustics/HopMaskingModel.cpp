#include "psychoacoustics/HopMaskingModel.h"
#include <algorithm>

namespace Psychoacoustics {

  HopMaskingModel::HopMaskingModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid,
      int windowSize,
      int hopSize)
      : IPsychoacousticModel(arrayPool, calibration, sampleRate, frequencyGrid),
        _windowSize(std::max(2, windowSize - windowSize % 2)),
        _hopSize(std::max(1, hopSize)) {
    // Start each channel with half a window of silence, so the first hop is centered on sample 0
    const int halfWindow = _windowSize / 2;
    for (ChannelState& channel : _channels) {
      channel.input.assign(halfWindow, 0.0f);
      channel.inputStartSample = -halfWindow;
    }
  }

  void HopMaskingModel::processStereoInput(const float* left, const float* right, size_t numSamples) {
    // TODO: stereo masking. Both channels' spectra are available at the same hop here, so a later
    // version could let each channel's signal partially mask the other's noise
    const float* inputs[kNumChannels] = {left, right};
    for (int c = 0; c < kNumChannels; ++c) {
      append(inputs[c], _channels[c].input, numSamples);
      processAvailableInput(c);
    }
  }

  void HopMaskingModel::processStreamEnd() {
    if (_isStreamEnded) {
      return;
    }
    // Half a window of silence completes the windows centered on the final input samples
    FloatArray silence(_windowSize / 2, 0.0f);
    for (int c = 0; c < kNumChannels; ++c) {
      append(silence.data(), _channels[c].input, silence.size());
      processAvailableInput(c);
    }
    _isStreamEnded = true;
  }

  bool HopMaskingModel::isReadyThrough(int64_t endSample) const {
    if (_isStreamEnded) {
      return true;
    }
    for (const ChannelState& channel : _channels) {
      if (channel.nextHopIndex * _hopSize < endSample) {
        return false;
      }
    }
    return true;
  }

  FloatArrayPtr HopMaskingModel::getThresholdsDbSpl(int channel, int64_t startSample, int64_t endSample) const {
    const int numOutputs = _frequencyGrid.count;
    FloatArrayPtr result;
    float* out = nullptr;
    if (channel >= 0 && channel < kNumChannels) {
      for (const Hop& hop : _channels[channel].hops) {
        if (hop.centerSample < startSample) {
          continue;
        }
        if (hop.centerSample >= endSample) {
          break;
        }
        const float* t = hop.thresholdsDbSpl->data();
        if (!result) {
          result = _arrayPool->acquireFloats(numOutputs);
          out = result->data();
          copyArrayValues(t, out, numOutputs);
        } else {
          for (int k = 0; k < numOutputs; ++k) {
            out[k] = std::min(out[k], t[k]);
          }
        }
      }
    }
    return result ? result : copyAbsoluteThresholds();
  }

  void HopMaskingModel::discardBefore(int channel, int64_t sample) {
    if (channel < 0 || channel >= kNumChannels) {
      return;
    }
    std::deque<Hop>& hops = _channels[channel].hops;
    while (!hops.empty() && hops.front().centerSample < sample) {
      hops.pop_front();
    }
  }

  void HopMaskingModel::processAvailableInput(int channelIndex) {
    ChannelState& channel = _channels[channelIndex];
    const int64_t halfWindow = _windowSize / 2;
    while (true) {
      const int64_t center = channel.nextHopIndex * _hopSize;
      const int64_t windowStart = center - halfWindow;
      const int64_t availableEnd = channel.inputStartSample + static_cast<int64_t>(channel.input.size());
      if (center + halfWindow > availableEnd) {
        break;
      }
      Hop hop;
      hop.centerSample = center;
      hop.thresholdsDbSpl = _arrayPool->acquireFloats(_frequencyGrid.count);
      computeHopThresholds(channelIndex, &channel.input[windowStart - channel.inputStartSample], *hop.thresholdsDbSpl);
      channel.hops.push_back(std::move(hop));
      channel.nextHopIndex++;

      // Drop input before the next hop's window
      const int64_t nextWindowStart = channel.nextHopIndex * _hopSize - halfWindow;
      const int64_t numToDrop = std::min<int64_t>(
        nextWindowStart - channel.inputStartSample, static_cast<int64_t>(channel.input.size()));
      if (numToDrop > 0) {
        trimStart(channel.input, static_cast<size_t>(numToDrop));
        channel.inputStartSample += numToDrop;
      }
    }
  }

} // namespace
