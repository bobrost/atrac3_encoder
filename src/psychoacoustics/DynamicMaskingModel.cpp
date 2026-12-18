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
    const float hopMs = 1000.0f * static_cast<float>(_hopSize) / rate;
    _postMaskingDecayPerHop = (_options.postMaskingDecayDbPerMs > 0.0f) ?
      decibelsToPowerRatio(-_options.postMaskingDecayDbPerMs * hopMs) : 0.0f;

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

    buildBands();
    _numFftBins = fftSize / 2 + 1;
    _fftReal.resize(fftSize);
    _fftImag.resize(fftSize);
    _binIntensity.resize(_numFftBins);
    _outputIntensity.resize(_frequencyGrid.count);
    _analysis.resize(_bands.size());

    // Start each channel with half a window of silence, so the first hop is centered on sample 0
    const int halfWindow = fftSize / 2;
    for (ChannelState& channel : _channels) {
      channel.input.assign(halfWindow, 0.0f);
      channel.inputStartSample = -halfWindow;
      channel.previousBandThreshold.assign(_bands.size(), 0.0f);
    }
  }

  void DynamicMaskingModel::buildBands() {
    const float rate = static_cast<float>(_sampleRate);
    const float nyquistHz = rate * 0.5f;
    const float bandWidthBark = _options.bandWidthBark;

    // Bands evenly spaced in Bark from 0 Hz up to Nyquist (the last one cut short at Nyquist)
    const int numBands = std::max(1, static_cast<int>(std::ceil(hzToBark(nyquistHz) / bandWidthBark)));
    _bands.assign(numBands, MaskingBand());
    for (int b = 0; b < numBands; ++b) {
      MaskingBand& band = _bands[b];
      band.lowHz = (b == 0) ? 0.0f : std::min(barkToHz(static_cast<float>(b) * bandWidthBark), nyquistHz);
      band.highHz = (b == numBands - 1) ? nyquistHz :
        std::min(barkToHz(static_cast<float>(b + 1) * bandWidthBark), nyquistHz);
      band.centerBark = (static_cast<float>(b) + 0.5f) * bandWidthBark;
      band.centerHz = barkToHz(band.centerBark);
    }

    // Which FFT bins feed each band. Goal: each band's energy should be the signal power within
    // its frequency range. At low frequencies a half-Bark band (about 50 Hz) is barely wider than
    // an FFT bin (43 Hz at 44.1 kHz with a 1024 FFT), so giving each bin wholly to one band would
    // make a band's energy jump between one bin's worth and two as the bins and band edges line
    // up, and a sound just across a band edge would land entirely in the wrong band.
    // How: treat each bin's power as spread evenly over the frequency range it represents, from
    // half a bin below its center frequency to half a bin above (clipped to 0 Hz and Nyquist).
    // A band takes the fraction of that range that falls inside it. Every bin's fractions across
    // all bands add up to 1, so no power is lost or counted twice.
    const int fftSize = _options.fftSize;
    const int numFftBins = fftSize / 2 + 1;
    const float fftBinHz = rate / static_cast<float>(fftSize);
    for (MaskingBand& band : _bands) {
      band.firstFftBin = -1;
      for (int k = 0; k < numFftBins; ++k) {
        const float binLowHz = std::max(0.0f, (static_cast<float>(k) - 0.5f) * fftBinHz);
        const float binHighHz = std::min(nyquistHz, (static_cast<float>(k) + 0.5f) * fftBinHz);
        const float overlapHz = std::min(binHighHz, band.highHz) - std::max(binLowHz, band.lowHz);
        if (overlapHz <= 0.0f) {
          continue;
        }
        if (band.firstFftBin < 0) {
          band.firstFftBin = k;
        }
        // Bins overlapping a band are contiguous, so this fills the band's range in order
        band.fftBinFractions.resize(k - band.firstFftBin + 1, 0.0f);
        band.fftBinFractions[k - band.firstFftBin] = overlapHz / (binHighHz - binLowHz);
      }
      band.firstFftBin = std::max(band.firstFftBin, 0);
    }

    // Spreading gains from every masker band into each band. Each band's gains are normalized to
    // sum to 1, so a flat spectrum spreads to itself unchanged (as in Johnston's model): the
    // threshold then sits exactly the masking offset below a steady noise, whatever the band width
    for (MaskingBand& maskee : _bands) {
      maskee.spreadingFrom.resize(numBands);
      float sum = 0.0f;
      for (int j = 0; j < numBands; ++j) {
        const float dz = maskee.centerBark - _bands[j].centerBark;
        maskee.spreadingFrom[j] = decibelsToPowerRatio(schroederSpreadingDb(dz));
        sum += maskee.spreadingFrom[j];
      }
      for (float& gain : maskee.spreadingFrom) {
        gain /= sum;
      }
    }

    // Low-frequency minimum signal-to-mask ratio: full strength up to minSignalToMaskFullBark,
    // tapering linearly to nothing at minSignalToMaskEndBark
    const float fullBark = _options.minSignalToMaskFullBark;
    const float endBark = std::max(_options.minSignalToMaskEndBark, fullBark + 1e-3f);
    for (MaskingBand& band : _bands) {
      const float strength = std::clamp((endBark - band.centerBark) / (endBark - fullBark), 0.0f, 1.0f);
      band.maxThresholdRatio = decibelsToPowerRatio(-_options.minSignalToMaskDb * strength);
    }

    // Output frequencies each band covers. Output k represents [hz - spacing/2, hz + spacing/2]
    // (clipped to 0 Hz and Nyquist), and receives the fraction of each band's threshold that its
    // range overlaps: the band's masked noise is spread evenly across the band
    const int numOutputs = _frequencyGrid.count;
    for (MaskingBand& band : _bands) {
      band.firstOutput = -1;
      const float bandHz = band.highHz - band.lowHz;
      for (int k = 0; k < numOutputs && bandHz > 0.0f; ++k) {
        const float centerHz = _frequencyGrid.getHz(k);
        const float lowHz = std::max(0.0f, centerHz - 0.5f * _frequencyGrid.spacingHz);
        const float highHz = std::min(nyquistHz, centerHz + 0.5f * _frequencyGrid.spacingHz);
        const float overlapHz = std::min(highHz, band.highHz) - std::max(lowHz, band.lowHz);
        if (overlapHz <= 0.0f) {
          continue;
        }
        if (band.firstOutput < 0) {
          band.firstOutput = k;
        }
        band.outputFractions.resize(k - band.firstOutput + 1, 0.0f);
        band.outputFractions[k - band.firstOutput] = overlapHz / bandHz;
      }
      band.firstOutput = std::max(band.firstOutput, 0);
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
      computeHopThresholds(channel, &channel.input[windowStart - channel.inputStartSample], *hop.thresholdsDbSpl);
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

  void DynamicMaskingModel::computeHopThresholds(
      ChannelState& channel, const float* windowSamples, FloatArray& outThresholdsDbSpl) {
    measureBinIntensities(windowSamples);
    measureBandEnergies();
    measureBandTonality();
    if (_options.useLevelDependentSpreading) {
      computeLevelDependentSpreading();
    }
    spreadAndOffsetThresholds();
    applyMinimumSignalToMask();
    applyPostMasking(channel);
    writeOutputThresholds(outThresholdsDbSpl);
  }

  void DynamicMaskingModel::measureBinIntensities(const float* windowSamples) {
    // Physical power per FFT bin, in squared amplitude units, calibrated so that a sine of
    // amplitude A sums to A^2 across its bins
    const int fftSize = _options.fftSize;
    copyWindowedArrayValues(windowSamples, _window.data(), _fftReal.data(), fftSize);
    std::fill(_fftImag.begin(), _fftImag.end(), 0.0f);
    FFT::forwardFFT(_fftReal.data(), _fftImag.data(), fftSize);
    const float intensityScale = 1.0f / (_windowGain * _windowGain * _equivalentNoiseBandwidthBins);
    for (int k = 0; k < _numFftBins; ++k) {
      _binIntensity[k] = (_fftReal[k] * _fftReal[k] + _fftImag[k] * _fftImag[k]) * intensityScale;
    }
  }

  void DynamicMaskingModel::measureBandEnergies() {
    // Each band collects its share of every bin that overlaps it (see buildBands)
    for (size_t b = 0; b < _bands.size(); ++b) {
      const MaskingBand& band = _bands[b];
      float energy = 0.0f;
      for (size_t i = 0; i < band.fftBinFractions.size(); ++i) {
        energy += _binIntensity[band.firstFftBin + i] * band.fftBinFractions[i];
      }
      _analysis[b].energy = energy;
    }
  }

  void DynamicMaskingModel::measureBandTonality() {
    // Tonality from spectral flatness: the geometric mean of the bin powers over their arithmetic
    // mean. A tone concentrates its power in a few bins (low flatness); noise spreads it evenly
    // (flatness near 1, 0 dB). A narrow band holds too few bins to judge alone, so each band is
    // judged over the bins of itself and its two neighbors. Fewer than 3 bins counts as tonal,
    // the more cautious choice, since tones mask less than noise
    const float minAmplitude = _calibration.fullScaleAmplitude * LoudnessCalibration::kMinFullScaleFraction;
    const float minIntensity = minAmplitude * minAmplitude;
    const int numBands = static_cast<int>(_bands.size());
    for (int b = 0; b < numBands; ++b) {
      const MaskingBand& below = _bands[std::max(0, b - 1)];
      const MaskingBand& above = _bands[std::min(numBands - 1, b + 1)];
      const int first = below.firstFftBin;
      const int end = above.firstFftBin + static_cast<int>(above.fftBinFractions.size());
      const int count = end - first;
      if (count < 3) {
        _analysis[b].tonality = 1.0f;
        continue;
      }
      double sum = 0.0, logSum = 0.0;
      for (int k = first; k < end; ++k) {
        const double power = static_cast<double>(_binIntensity[k]) + minIntensity;
        sum += power;
        logSum += std::log(power);
      }
      const double arithmeticMean = sum / count;
      const double geometricMean = std::exp(logSum / count);
      const float flatnessDb = powerRatioToDecibels(static_cast<float>(geometricMean / arithmeticMean));
      _analysis[b].tonality = clamp(flatnessDb / kFullyTonalFlatnessDb, 0.0f, 1.0f);
    }
  }

  void DynamicMaskingModel::computeLevelDependentSpreading() {
    // Terhardt's slope above a masker, -24 - 230/f + 0.2 L dB/Bark, compared to the fixed
    // spreading function's asymptotic -10 dB/Bark, as an intensity factor per band of distance
    constexpr float kFixedUpperSlopeDbPerBark = -10.0f;
    for (size_t j = 0; j < _bands.size(); ++j) {
      const float levelDbSpl = _calibration.intensityToDbSpl(_analysis[j].energy);
      const float slopeDbPerBark = std::min(0.0f,
        -24.0f - 230.0f / std::max(_bands[j].centerHz, 20.0f) + 0.2f * levelDbSpl);
      _analysis[j].upwardSpreadingStep = decibelsToPowerRatio(
        (slopeDbPerBark - kFixedUpperSlopeDbPerBark) * _options.bandWidthBark);
    }
  }

  void DynamicMaskingModel::spreadAndOffsetThresholds() {
    // Each band's masking comes from the energy of every band spread into it, lowered by an
    // offset that depends on how tonal the band is: noise masks more than a tone does
    const bool isLevelDependent = _options.useLevelDependentSpreading;
    for (size_t i = 0; i < _bands.size(); ++i) {
      const MaskingBand& maskee = _bands[i];
      float spreadEnergy = 0.0f;
      for (size_t j = 0; j < _bands.size(); ++j) {
        float gain = maskee.spreadingFrom[j];
        if (isLevelDependent && i > j) {
          gain *= std::pow(_analysis[j].upwardSpreadingStep, static_cast<float>(i - j));
        }
        spreadEnergy += _analysis[j].energy * gain;
      }
      const float tonality = _analysis[i].tonality;
      const float offsetDb = tonality * (kTonalMaskerOffsetBaseDb + maskee.centerBark)
        + (1.0f - tonality) * kNoiseMaskerOffsetDb;
      _analysis[i].threshold = spreadEnergy * decibelsToPowerRatio(-offsetDb);
    }
  }

  void DynamicMaskingModel::applyMinimumSignalToMask() {
    // A low band's threshold stays at least minSignalToMaskDb below its own energy, so loud bass
    // nearby can't mask it completely. Bands above the low-frequency range are left alone: there,
    // masking spread in from neighbors may rightly exceed a band's own (perhaps zero) energy
    for (size_t b = 0; b < _bands.size(); ++b) {
      const float maxRatio = _bands[b].maxThresholdRatio;
      if (maxRatio < 1.0f) {
        BandAnalysis& analysis = _analysis[b];
        analysis.threshold = std::min(analysis.threshold, analysis.energy * maxRatio);
      }
    }
  }

  void DynamicMaskingModel::applyPostMasking(ChannelState& channel) {
    // A band's threshold rises at once with new energy, but falls no faster than the decay rate
    for (size_t b = 0; b < _bands.size(); ++b) {
      float& threshold = _analysis[b].threshold;
      threshold = std::max(threshold, channel.previousBandThreshold[b] * _postMaskingDecayPerHop);
      channel.previousBandThreshold[b] = threshold;
    }
  }

  void DynamicMaskingModel::writeOutputThresholds(FloatArray& outThresholdsDbSpl) {
    // Each output frequency gets its share of the band thresholds it overlaps, in dB SPL,
    // floored at the absolute threshold of hearing
    std::fill(_outputIntensity.begin(), _outputIntensity.end(), 0.0f);
    for (size_t b = 0; b < _bands.size(); ++b) {
      const MaskingBand& band = _bands[b];
      for (size_t i = 0; i < band.outputFractions.size(); ++i) {
        _outputIntensity[band.firstOutput + i] += _analysis[b].threshold * band.outputFractions[i];
      }
    }
    float* out = outThresholdsDbSpl.data();
    for (int k = 0; k < _frequencyGrid.count; ++k) {
      out[k] = std::max(_calibration.intensityToDbSpl(_outputIntensity[k]), _absoluteThresholdsDbSpl[k]);
    }
  }

} // namespace
