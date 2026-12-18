#include "psychoacoustics/DynamicMaskingModel.h"
#include "dsp/FFT.h"
#include "util/MathUtil.h"
#include <algorithm>
#include <cmath>

namespace Psychoacoustics {

  namespace {
    // Masking offsets (Johnston, 1988): how far below the spread masker energy the masking
    // threshold sits, for a tonal masker (14.5 + bark dB) and a noise-like masker (5.5 dB)
    constexpr float kTonalMaskerOffsetBaseDb = 14.5f;
    constexpr float kNoiseMaskerOffsetDb = 5.5f;
    // Spectral flatness (in dB) at or below which a band counts as fully tonal. White noise
    // measures about -2.5 dB, a single windowed sine over a few bins well below -30 dB
    constexpr float kFullyTonalFlatnessDb = -30.0f;

    // Schroeder spreading function: the masking level, in dB relative to the masker, at a
    // maskee dz Bark above the masker (negative dz is below). About 0 dB at dz = 0, falling
    // about 25 dB per Bark below the masker and about 10 dB per Bark above it.
    float schroederSpreadingDb(float dz) {
      float x = dz + 0.474f;
      return 15.81f + 7.5f * x - 17.5f * std::sqrt(1.0f + x * x);
    }
  }

  DynamicMaskingModel::DynamicMaskingModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid,
      const Options& options)
      : IPsychoacousticModel(arrayPool, calibration, sampleRate, frequencyGrid),
        _options(options) {
    if (!isPowerOfTwo(_options.fftSize) || _options.fftSize < 2) {
      _options.fftSize = 1024;
    }
    _options.bandWidthBark = std::max(0.05f, _options.bandWidthBark);
    const int fftSize = _options.fftSize;
    const float rate = static_cast<float>(sampleRate);
    const float nyquistHz = rate * 0.5f;
    _hopSize = std::max(1, static_cast<int>(std::lround(_options.hopSeconds * rate)));

    // Periodic Hann window, with its coherent gain (sum / 2) so a sine of amplitude A peaks at A
    _window.resize(fftSize);
    float windowSum = 0.0f, windowSumSquares = 0.0f;
    for (int i = 0; i < fftSize; ++i) {
      _window[i] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(fftSize)));
      windowSum += _window[i];
      windowSumSquares += _window[i] * _window[i];
    }
    _windowGain = windowSum * 0.5f;
    // The window spreads each component over several bins, so summing bin intensities overcounts
    // power by the equivalent noise bandwidth (1.5 bins for Hann). Dividing it out makes a band's
    // summed energy its physical power: a sine of amplitude A sums to A^2 (its full-scale-sine
    // calibrated level) wherever it falls, and white noise sums to twice its variance per bandwidth
    _equivalentNoiseBandwidthBins = static_cast<float>(fftSize) * windowSumSquares / (windowSum * windowSum);

    // Analysis bands, evenly spaced in Bark up to Nyquist
    const float bandWidth = _options.bandWidthBark;
    _numBands = std::max(1, static_cast<int>(std::ceil(hzToBark(nyquistHz) / bandWidth)));
    _bandCenterBark.resize(_numBands);
    for (int b = 0; b < _numBands; ++b) {
      _bandCenterBark[b] = (static_cast<float>(b) + 0.5f) * bandWidth;
    }

    // FFT bins (0 Hz to Nyquist inclusive) to bands. Bins increase in frequency, so each band's
    // bins are contiguous
    _numFftBins = fftSize / 2 + 1;
    _fftBinBand.resize(_numFftBins);
    _bandFirstFftBin.assign(_numBands, _numFftBins);
    _bandEndFftBin.assign(_numBands, 0);
    const float fftBinHz = rate / static_cast<float>(fftSize);
    for (int k = 0; k < _numFftBins; ++k) {
      int b = static_cast<int>(hzToBark(static_cast<float>(k) * fftBinHz) / bandWidth);
      b = clamp(b, 0, _numBands - 1);
      _fftBinBand[k] = b;
      _bandFirstFftBin[b] = std::min(_bandFirstFftBin[b], k);
      _bandEndFftBin[b] = std::max(_bandEndFftBin[b], k + 1);
    }

    // Each output frequency covers [hz - spacing/2, hz + spacing/2] (within 0 Hz to Nyquist), and
    // gets the fraction of each band's threshold that its range overlaps
    FloatArray bandEdgeHz(_numBands + 1);
    for (int b = 0; b <= _numBands; ++b) {
      bandEdgeHz[b] = std::min(barkToHz(static_cast<float>(b) * bandWidth), nyquistHz);
    }
    bandEdgeHz[0] = 0.0f;
    bandEdgeHz[_numBands] = nyquistHz;
    const int numOutputs = _frequencyGrid.count;
    _outputShareStart.assign(numOutputs + 1, 0);
    for (int k = 0; k < numOutputs; ++k) {
      _outputShareStart[k] = static_cast<int>(_outputShares.size());
      const float centerHz = _frequencyGrid.getHz(k);
      const float lowHz = std::max(0.0f, centerHz - 0.5f * _frequencyGrid.spacingHz);
      const float highHz = std::min(nyquistHz, centerHz + 0.5f * _frequencyGrid.spacingHz);
      for (int b = 0; b < _numBands; ++b) {
        const float overlapHz = std::min(highHz, bandEdgeHz[b + 1]) - std::max(lowHz, bandEdgeHz[b]);
        const float bandHz = bandEdgeHz[b + 1] - bandEdgeHz[b];
        if (overlapHz > 0.0f && bandHz > 0.0f) {
          _outputShares.push_back({b, overlapHz / bandHz});
        }
      }
    }
    _outputShareStart[numOutputs] = static_cast<int>(_outputShares.size());

    // Spreading gains between every pair of bands. Each maskee row is normalized to sum to 1, so
    // a flat spectrum spreads to itself unchanged (as in Johnston's model): the threshold then
    // sits exactly the masking offset below a steady noise, regardless of the band width
    _spreading.resize(_numBands * _numBands);
    for (int i = 0; i < _numBands; ++i) {
      float rowSum = 0.0f;
      for (int j = 0; j < _numBands; ++j) {
        float dz = _bandCenterBark[i] - _bandCenterBark[j];
        float gain = decibelsToPowerRatio(schroederSpreadingDb(dz));
        _spreading[i * _numBands + j] = gain;
        rowSum += gain;
      }
      for (int j = 0; j < _numBands; ++j) {
        _spreading[i * _numBands + j] /= rowSum;
      }
    }

    _fftReal.resize(fftSize);
    _fftImag.resize(fftSize);
    _binIntensity.resize(_numFftBins);
    _bandEnergy.resize(_numBands);
    _bandTonality.resize(_numBands);
    _bandThreshold.resize(_numBands);

    // Start each channel with half a window of silence, so the first hop is centered on sample 0
    const int halfWindow = fftSize / 2;
    for (ChannelState& channel : _channels) {
      channel.input.assign(halfWindow, 0.0f);
      channel.inputStartSample = -halfWindow;
    }
  }

  void DynamicMaskingModel::processStereoInput(const float* left, const float* right, size_t numSamples) {
    // TODO: stereo masking. Both channels' spectra are available at the same hop here, so a later
    // version could let each channel's signal partially mask the other's noise
    const float* inputs[kNumChannels] = {left, right};
    for (int c = 0; c < kNumChannels; ++c) {
      append(inputs[c], _channels[c].input, numSamples);
      processAvailableInput(_channels[c]);
    }
  }

  void DynamicMaskingModel::processStreamEnd() {
    if (_isStreamEnded) {
      return;
    }
    // Half a window of silence completes the windows centered on the final input samples
    FloatArray silence(_options.fftSize / 2, 0.0f);
    for (ChannelState& channel : _channels) {
      append(silence.data(), channel.input, silence.size());
      processAvailableInput(channel);
    }
    _isStreamEnded = true;
  }

  bool DynamicMaskingModel::isReadyThrough(int64_t endSample) const {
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

  FloatArrayPtr DynamicMaskingModel::getThresholdsDbSpl(int channel, int64_t startSample, int64_t endSample) const {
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

  void DynamicMaskingModel::discardBefore(int channel, int64_t sample) {
    if (channel < 0 || channel >= kNumChannels) {
      return;
    }
    std::deque<Hop>& hops = _channels[channel].hops;
    while (!hops.empty() && hops.front().centerSample < sample) {
      hops.pop_front();
    }
  }

  void DynamicMaskingModel::processAvailableInput(ChannelState& channel) {
    const int64_t halfWindow = _options.fftSize / 2;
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
      computeHopThresholds(&channel.input[windowStart - channel.inputStartSample], *hop.thresholdsDbSpl);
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

  void DynamicMaskingModel::computeHopThresholds(const float* windowSamples, FloatArray& outThresholdsDbSpl) {
    // Physical power per FFT bin, in squared amplitude units (calibrated so a sine of amplitude A
    // sums to A^2 across its bins)
    const int fftSize = _options.fftSize;
    copyWindowedArrayValues(windowSamples, _window.data(), _fftReal.data(), fftSize);
    std::fill(_fftImag.begin(), _fftImag.end(), 0.0f);
    FFT::forwardFFT(_fftReal.data(), _fftImag.data(), fftSize);
    const float intensityScale = 1.0f / (_windowGain * _windowGain * _equivalentNoiseBandwidthBins);
    for (int k = 0; k < _numFftBins; ++k) {
      _binIntensity[k] = (_fftReal[k] * _fftReal[k] + _fftImag[k] * _fftImag[k]) * intensityScale;
    }

    // Energy per band
    std::fill(_bandEnergy.begin(), _bandEnergy.end(), 0.0f);
    for (int k = 0; k < _numFftBins; ++k) {
      _bandEnergy[_fftBinBand[k]] += _binIntensity[k];
    }

    // Tonality per band (0 = noise-like, 1 = tonal) from the spectral flatness (geometric mean
    // over arithmetic mean) of the band and its neighbors, since a narrow band holds too few
    // bins to judge alone. Too few bins to judge counts as tonal, the more cautious choice
    const float minAmplitude = _calibration.fullScaleAmplitude * LoudnessCalibration::kMinFullScaleFraction;
    const float minIntensity = minAmplitude * minAmplitude;
    for (int b = 0; b < _numBands; ++b) {
      int first = _numFftBins, end = 0;
      for (int n = std::max(0, b - 1); n <= std::min(_numBands - 1, b + 1); ++n) {
        if (_bandFirstFftBin[n] < _bandEndFftBin[n]) {
          first = std::min(first, _bandFirstFftBin[n]);
          end = std::max(end, _bandEndFftBin[n]);
        }
      }
      const int count = end - first;
      if (count < 3) {
        _bandTonality[b] = 1.0f;
        continue;
      }
      double sum = 0.0, logSum = 0.0;
      for (int k = first; k < end; ++k) {
        double v = static_cast<double>(_binIntensity[k]) + minIntensity;
        sum += v;
        logSum += std::log(v);
      }
      const double arithmeticMean = sum / count;
      const double geometricMean = std::exp(logSum / count);
      const float flatnessDb = powerRatioToDecibels(static_cast<float>(geometricMean / arithmeticMean));
      _bandTonality[b] = clamp(flatnessDb / kFullyTonalFlatnessDb, 0.0f, 1.0f);
    }

    // Spread each band's energy to its neighbors, then lower it by the masking offset
    for (int i = 0; i < _numBands; ++i) {
      const float* spreadRow = &_spreading[i * _numBands];
      float spreadEnergy = 0.0f;
      for (int j = 0; j < _numBands; ++j) {
        spreadEnergy += _bandEnergy[j] * spreadRow[j];
      }
      const float tonality = _bandTonality[i];
      const float offsetDb = tonality * (kTonalMaskerOffsetBaseDb + _bandCenterBark[i])
        + (1.0f - tonality) * kNoiseMaskerOffsetDb;
      _bandThreshold[i] = spreadEnergy * decibelsToPowerRatio(-offsetDb);
    }

    // Each output frequency gets its share of the band thresholds, in dB SPL, floored at the
    // absolute threshold of hearing
    float* out = outThresholdsDbSpl.data();
    for (int k = 0; k < _frequencyGrid.count; ++k) {
      float intensity = 0.0f;
      for (int s = _outputShareStart[k]; s < _outputShareStart[k + 1]; ++s) {
        intensity += _bandThreshold[_outputShares[s].band] * _outputShares[s].fraction;
      }
      out[k] = std::max(_calibration.intensityToDbSpl(intensity), _absoluteThresholdsDbSpl[k]);
    }
  }

} // namespace
