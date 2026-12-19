#include "psychoacoustics/PeaqMaskingModel.h"
#include "dsp/FFT.h"
#include "util/MathUtil.h"
#include <algorithm>
#include <cmath>

namespace Psychoacoustics {

  namespace {
    constexpr float kLowestHz = 80.0f;
    constexpr float kHighestHz = 18000.0f;
    constexpr float kBandWidthBark = 0.25f;
    // Spreading slopes, in dB per Bark: below a masker, and the fixed part of the slope above it
    constexpr float kLowerSlopeDbPerBark = 27.0f;
    constexpr float kUpperSlopeBaseDbPerBark = 24.0f;
    // Spread contributions add as powers with this exponent (1 would be a plain energy sum)
    constexpr float kSpreadingExponent = 0.4f;
    // Time spreading constants, in seconds: at 100 Hz, and the limit at high frequencies
    constexpr float kTimeConstantAt100Hz = 0.030f;
    constexpr float kMinTimeConstant = 0.008f;
    // Mask offsets: 3 dB up to 12 Bark, then 0.25 dB per Bark
    constexpr float kLowMaskOffsetDb = 3.0f;
    constexpr float kMaskOffsetBreakBark = 12.0f;
    constexpr float kMaskOffsetDbPerBark = 0.25f;

    // PEAQ's Bark scale (Schroeder's approximation)
    float peaqHzToBark(float hz) { return 7.0f * std::asinh(hz / 650.0f); }
    float peaqBarkToHz(float bark) { return 650.0f * std::sinh(bark / 7.0f); }

    // Outer and middle ear frequency response, in dB (as in PEAQ)
    float earWeightingDb(float hz) {
      const float khz = std::max(hz, 1.0f) / 1000.0f;
      return -0.6f * 3.64f * std::pow(khz, -0.8f)
        + 6.5f * std::exp(-0.6f * (khz - 3.3f) * (khz - 3.3f))
        - 1e-3f * std::pow(khz, 3.6f);
    }

    // Internal ear noise, in SPL power units (as in PEAQ)
    float internalNoisePower(float hz) {
      return std::pow(10.0f, 0.4f * 0.364f * std::pow(hz / 1000.0f, -0.8f));
    }

    // Overlap, in Hz, of two frequency ranges
    float overlapHz(float lowA, float highA, float lowB, float highB) {
      return std::max(0.0f, std::min(highA, highB) - std::max(lowA, lowB));
    }
  }

  PeaqMaskingModel::PeaqMaskingModel(
      std::shared_ptr<ArrayPool> arrayPool,
      const LoudnessCalibration& calibration,
      int sampleRate,
      const FrequencyGrid& frequencyGrid)
      : HopMaskingModel(arrayPool, calibration, sampleRate, frequencyGrid, kFftSize, kHopSize) {
    // Hann window. Bin power / (coherent gain^2 * equivalent noise bandwidth) is physical power,
    // so a sine of amplitude A sums to A^2 across its bins; then scale to SPL power (1 = 0 dB SPL)
    _window.resize(kFftSize);
    float windowSum = 0.0f, windowSumSquares = 0.0f;
    for (int i = 0; i < kFftSize; ++i) {
      _window[i] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(kFftSize)));
      windowSum += _window[i];
      windowSumSquares += _window[i] * _window[i];
    }
    const float windowGain = windowSum * 0.5f;
    const float equivalentNoiseBandwidthBins = static_cast<float>(kFftSize) * windowSumSquares / (windowSum * windowSum);
    _binPowerToSplPower = _calibration.dbSplToIntensity(0.0f) > 0.0f ?
      1.0f / (windowGain * windowGain * equivalentNoiseBandwidthBins * _calibration.dbSplToIntensity(0.0f)) : 1.0f;

    const int numFftBins = kFftSize / 2 + 1;
    const float fftBinHz = static_cast<float>(sampleRate) / static_cast<float>(kFftSize);
    _fftBinWeight.resize(numFftBins);
    for (int k = 0; k < numFftBins; ++k) {
      _fftBinWeight[k] = decibelsToPowerRatio(earWeightingDb(static_cast<float>(k) * fftBinHz));
    }
    _outputWeight.resize(_frequencyGrid.count);
    for (int i = 0; i < _frequencyGrid.count; ++i) {
      _outputWeight[i] = decibelsToPowerRatio(earWeightingDb(_frequencyGrid.getHz(i)));
    }

    buildBands();
    _fftReal.resize(kFftSize);
    _fftImag.resize(kFftSize);
    _outputPower.resize(_frequencyGrid.count);
    _bandEnergy.resize(_bands.size());
    _excitation.resize(_bands.size());
    for (auto& previous : _previousExcitation) {
      previous.assign(_bands.size(), 0.0f);
    }
  }

  void PeaqMaskingModel::buildBands() {
    const float rate = static_cast<float>(_sampleRate);
    const float topHz = std::min(kHighestHz, 0.5f * rate);
    const float lowBark = peaqHzToBark(kLowestHz);
    const float topBark = peaqHzToBark(topHz);
    const float fftBinHz = rate / static_cast<float>(kFftSize);
    const float hopSeconds = static_cast<float>(kHopSize) / rate;
    const int numBands = std::max(0, static_cast<int>(std::ceil((topBark - lowBark) / kBandWidthBark)));
    _bands.clear();
    for (int b = 0; b < numBands; ++b) {
      Band band;
      band.lowHz = peaqBarkToHz(lowBark + static_cast<float>(b) * kBandWidthBark);
      band.highHz = std::min(topHz, peaqBarkToHz(lowBark + static_cast<float>(b + 1) * kBandWidthBark));
      band.centerHz = peaqBarkToHz(lowBark + (static_cast<float>(b) + 0.5f) * kBandWidthBark);

      // FFT bin k covers [(k - 0.5), (k + 0.5)] bin widths
      band.firstFftBin = static_cast<int>(std::floor(band.lowHz / fftBinHz + 0.5f));
      const int lastFftBin = std::min(kFftSize / 2, static_cast<int>(std::floor(band.highHz / fftBinHz + 0.5f)));
      for (int k = band.firstFftBin; k <= lastFftBin; ++k) {
        band.fftBinFractions.push_back(overlapHz(band.lowHz, band.highHz,
          (static_cast<float>(k) - 0.5f) * fftBinHz, (static_cast<float>(k) + 0.5f) * fftBinHz) / fftBinHz);
      }

      band.internalNoise = internalNoisePower(band.centerHz);
      const float timeConstant = kMinTimeConstant +
        (100.0f / band.centerHz) * (kTimeConstantAt100Hz - kMinTimeConstant);
      band.timeDecayPerHop = std::exp(-hopSeconds / timeConstant);
      const float bark = static_cast<float>(b) * kBandWidthBark;
      band.maskOffset = decibelsToPowerRatio(bark <= kMaskOffsetBreakBark ?
        kLowMaskOffsetDb : kMaskOffsetDbPerBark * bark);

      // Output frequency i covers its grid spacing around its center
      const float bandWidthHz = band.highHz - band.lowHz;
      band.firstOutput = -1;
      for (int i = 0; i < _frequencyGrid.count; ++i) {
        const float centerHz = _frequencyGrid.getHz(i);
        const float overlap = overlapHz(band.lowHz, band.highHz,
          centerHz - 0.5f * _frequencyGrid.spacingHz, centerHz + 0.5f * _frequencyGrid.spacingHz);
        if (overlap <= 0.0f) {
          if (band.firstOutput >= 0) {
            break;
          }
          continue;
        }
        if (band.firstOutput < 0) {
          band.firstOutput = i;
        }
        band.outputFractions.push_back(overlap / bandWidthHz);
      }
      band.firstOutput = std::max(band.firstOutput, 0);
      _bands.push_back(std::move(band));
    }

    // Spread a flat 0 dB spectrum to find each band's normalization
    std::vector<float> flat(_bands.size(), 1.0f), spread(_bands.size());
    spreadEnergies(flat, spread);
    for (size_t b = 0; b < _bands.size(); ++b) {
      _bands[b].spreadNormalization = spread[b] > 0.0f ? 1.0f / spread[b] : 1.0f;
    }
  }

  void PeaqMaskingModel::spreadEnergies(const std::vector<float>& energies, std::vector<float>& outExcitation) const {
    // Each masker band l spreads to band i with gain S(i, l): falling at the lower slope below l
    // and at a level-dependent upper slope above it. S is normalized to sum to 1 over i, then the
    // contributions (E_l * S)^0.4 are summed and raised back by 1 / 0.4. Since S changes by a
    // fixed ratio per band on each side of the masker, it's built by repeated multiplication
    const int numBands = static_cast<int>(_bands.size());
    std::fill(outExcitation.begin(), outExcitation.end(), 0.0f);
    const float lowerStep = decibelsToPowerRatio(-kLowerSlopeDbPerBark * kBandWidthBark);
    const float lowerStepPowered = std::pow(lowerStep, kSpreadingExponent);
    for (int l = 0; l < numBands; ++l) {
      const float energy = energies[l];
      if (energy <= 0.0f) {
        continue;
      }
      const float levelDb = powerRatioToDecibels(energy);
      const float upperSlopeDb = std::max(0.0f,
        kUpperSlopeBaseDbPerBark + 230.0f / _bands[l].centerHz - 0.2f * levelDb);
      const float upperStep = decibelsToPowerRatio(-upperSlopeDb * kBandWidthBark);
      // Sum of S over all bands, for the normalization
      float gainSum = 1.0f;
      float gain = 1.0f;
      for (int i = l - 1; i >= 0; --i) {
        gain *= lowerStep;
        gainSum += gain;
      }
      gain = 1.0f;
      for (int i = l + 1; i < numBands; ++i) {
        gain *= upperStep;
        gainSum += gain;
      }
      // Add (E_l * S(i, l) / sum)^0.4 to each band
      const float base = std::pow(energy / gainSum, kSpreadingExponent);
      const float upperStepPowered = std::pow(upperStep, kSpreadingExponent);
      outExcitation[l] += base;
      float contribution = base;
      for (int i = l - 1; i >= 0; --i) {
        contribution *= lowerStepPowered;
        outExcitation[i] += contribution;
      }
      contribution = base;
      for (int i = l + 1; i < numBands; ++i) {
        contribution *= upperStepPowered;
        outExcitation[i] += contribution;
      }
    }
    for (int i = 0; i < numBands; ++i) {
      outExcitation[i] = std::pow(outExcitation[i], 1.0f / kSpreadingExponent) * _bands[i].spreadNormalization;
    }
  }

  void PeaqMaskingModel::computeHopThresholds(int channel, const float* windowSamples, FloatArray& outThresholdsDbSpl) {
    // Ear-weighted FFT power, collected into bands, plus internal noise
    copyWindowedArrayValues(windowSamples, _window.data(), _fftReal.data(), kFftSize);
    std::fill(_fftImag.begin(), _fftImag.end(), 0.0f);
    FFT::forwardFFT(_fftReal.data(), _fftImag.data(), kFftSize);
    for (size_t b = 0; b < _bands.size(); ++b) {
      const Band& band = _bands[b];
      float energy = 0.0f;
      for (size_t j = 0; j < band.fftBinFractions.size(); ++j) {
        const int k = band.firstFftBin + static_cast<int>(j);
        const float power = (_fftReal[k] * _fftReal[k] + _fftImag[k] * _fftImag[k]) * _binPowerToSplPower;
        energy += power * _fftBinWeight[k] * band.fftBinFractions[j];
      }
      _bandEnergy[b] = energy + band.internalNoise;
    }

    // Frequency spreading, then time spreading, then the mask offset
    spreadEnergies(_bandEnergy, _excitation);
    std::vector<float>& previous = _previousExcitation[channel];
    std::fill(_outputPower.begin(), _outputPower.end(), 0.0f);
    for (size_t b = 0; b < _bands.size(); ++b) {
      const Band& band = _bands[b];
      const float decay = band.timeDecayPerHop;
      previous[b] = decay * previous[b] + (1.0f - decay) * _excitation[b];
      const float mask = std::max(previous[b], _excitation[b]) / band.maskOffset;
      for (size_t i = 0; i < band.outputFractions.size(); ++i) {
        _outputPower[band.firstOutput + i] += mask * band.outputFractions[i];
      }
    }

    // Undo the ear weighting at each output. An output only partly inside 80 Hz to 18 kHz takes
    // the absolute threshold for the rest of its range
    const float nyquistHz = 0.5f * static_cast<float>(_sampleRate);
    const float coveredLowHz = _bands.empty() ? 0.0f : _bands.front().lowHz;
    const float coveredHighHz = _bands.empty() ? 0.0f : _bands.back().highHz;
    float* out = outThresholdsDbSpl.data();
    for (int i = 0; i < _frequencyGrid.count; ++i) {
      const float centerHz = _frequencyGrid.getHz(i);
      const float lowHz = std::max(0.0f, centerHz - 0.5f * _frequencyGrid.spacingHz);
      const float highHz = std::min(nyquistHz, centerHz + 0.5f * _frequencyGrid.spacingHz);
      const float widthHz = std::max(highHz - lowHz, 1e-6f);
      const float uncovered = 1.0f - overlapHz(lowHz, highHz, coveredLowHz, coveredHighHz) / widthHz;
      const float maskPower = _outputPower[i] / std::max(_outputWeight[i], 1e-12f);
      const float absolutePower = decibelsToPowerRatio(_absoluteThresholdsDbSpl[i]);
      out[i] = powerRatioToDecibels(std::max(maskPower + uncovered * absolutePower, 1e-12f));
    }
  }

} // namespace
