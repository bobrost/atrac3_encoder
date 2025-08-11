#include "QMF.h"

namespace Qmf {

  FloatArray mirrorCoefficients(const FloatArray& halfCoefficients, float scale) {
    size_t halfN = halfCoefficients.size();
    size_t n = halfN * 2;
    FloatArray result(n);
    for (size_t i=0; i<halfN; ++i) {
      result[i] = result[n-1-i] = (halfCoefficients[i] * scale);
    }
    return result;
  }

  void qmfCombineUpsample(
      const FloatArray& coefficients,
      float lowpass, float highpass,
      HistoryBuffer& demodulationBuffer,
      float& outSample1, float& outSample2) {
    // Demodulation
    demodulationBuffer.append(lowpass + highpass);
    demodulationBuffer.append(lowpass - highpass);

    // Calculate the odd and even sparse dot products between the coefficients
    // and the demodulation history
    int n = (int)coefficients.size();
    outSample1 = 0.0f;
    outSample2 = 0.0f;
    for (int i=0; i<n; i+=2) {
      outSample1 += coefficients[i+1] * demodulationBuffer[i+1-n];
      outSample2 += coefficients[i] * demodulationBuffer[i-n];

    }
  }

  void qmfCombineUpsample(
    const FloatArray& coefficients,
    const FloatArray& lowpass,
    const FloatArray& highpass,
    HistoryBuffer& demodulationBuffer,
    FloatArray& appendToOutput) {
    size_t n = lowpass.size();
    appendToOutput.reserve(appendToOutput.size() + (n*2));

    float s1, s2;
    for (size_t i=0; i<n; ++i) {
      qmfCombineUpsample(coefficients, lowpass[i], highpass[i],
        demodulationBuffer, s1, s2);
      appendToOutput.push_back(s1);
      appendToOutput.push_back(s2);
    }
  }

/*
  float sparseDotProduct(
    const FloatArray& a, int aOffset, int aStep,
    const HistoryBuffer& b, int bOffset, int bStep,
    int n) {
    float result = 0.0f;
    for (int i=0; i<n; ++i) {
      result += a[aOffset + i*aStep] * b[bOffset + i*bStep];
    }
    return result;
  }
  */

  void qmfSplitDownsample(
      const FloatArray& coefficients,
      float inputSample1, float inputSample2,
      HistoryBuffer& history,
      float& outLowpass, float& outHighpass) {
    // Process 2 input samples at a time so we can downsample the output
    history.append(inputSample1);
    history.append(inputSample2);

    // Calculate even and odd sparse dot products
    const int n = coefficients.size();
    float even = 0.0f;
    float odd = 0.0f;
    for (int i=0; i<n; i+=2) {
      even += coefficients[i] * history[-1-i];
      odd += coefficients[i+1] * history[-2-i];
    }
    outLowpass = (even + odd);
    outHighpass = (even - odd);
  }

  void QuadBandUpsampler::init(const FloatArray& halfCoefficients, float decodingScale) {
    _coefficients = Qmf::mirrorCoefficients(halfCoefficients, decodingScale);
    _numCoefficients = static_cast<int>(_coefficients.size());
    _history01 = HistoryBuffer(_numCoefficients);
    _history32 = HistoryBuffer(_numCoefficients);
    _history0132 = HistoryBuffer(_numCoefficients);
    clear();
  }

  void QuadBandUpsampler::clear() {
    _history01.clear();
    _history32.clear();
    _history0132.clear();
  }

  void QuadBandUpsampler::combineSubbands(
      float b0, float b1, float b2, float b3,
      float& out0, float& out1, float& out2, float& out3) {
    float out01[2];
    float out32[2];
    qmfCombineUpsample(_coefficients, b0, b1, _history01, out01[0], out01[1]);
    qmfCombineUpsample(_coefficients, b3, b2, _history32, out32[0], out32[1]);
    qmfCombineUpsample(_coefficients, out01[0], out32[0], _history0132, out0, out1);
    qmfCombineUpsample(_coefficients, out01[1], out32[1], _history0132, out2, out3);
  }

  int QuadBandUpsampler::combineSubbands(
      const FloatArray& b0, const FloatArray& b1,
      const FloatArray& b2, const FloatArray& b3,
      int numInputSamples,
      FloatArray& outputAppendTarget) {
    // TODO: account for initial 46 sample output delay
    int outputOffset = (int)outputAppendTarget.size();
    outputAppendTarget.resize(outputOffset + numInputSamples * 4);
    for (int i=0; i<numInputSamples; ++i, outputOffset+=4) {
      combineSubbands(
        b0[i], b1[i], b2[i], b3[i],
        outputAppendTarget[outputOffset],
        outputAppendTarget[outputOffset+1],
        outputAppendTarget[outputOffset+2],
        outputAppendTarget[outputOffset+3]);
    }
    return (numInputSamples * 4);
  }

  void DownsamplingSplitter::init(const FloatArray& halfCoefficients, float encodingScale) {
    _coefficients = mirrorCoefficients(halfCoefficients, encodingScale);
    _numCoefficients = (int)_coefficients.size();
    _history = HistoryBuffer(_numCoefficients);
    clear();
  }

  void DownsamplingSplitter::clear() {
    _prevInput = 0.0f;
    _evenSample = false;
    _outputDelay = std::max(0, _numCoefficients/2-1);
  }

  bool DownsamplingSplitter::processInput(float currInput, float& outLowpass, float& outHighpass) {
    // Since we process 2 input samples at a time, use a flag to check whether
    // we should queue this one until the next processing call
    if (!_evenSample) {
      _prevInput = currInput;
      _evenSample = true;
      return false;
    }
    // We have two samples ready, so update the QMF calculation
    _evenSample = false;
    qmfSplitDownsample(_coefficients, _prevInput, currInput, _history, outLowpass, outHighpass);
    // Check whether we are still blocked by the output delay
    if (_outputDelay > 0) {
      --_outputDelay;
      return false;
    }
    return true;
  }

    void QuadBandSplitter::init(const FloatArray& halfCoefficients, float encodingScale) {
      _splitterFull.init(halfCoefficients, encodingScale);
      _splitter01.init(halfCoefficients, encodingScale);
      _splitter32.init(halfCoefficients, encodingScale);
      clear();
    }

    void QuadBandSplitter::clear() {
      _splitterFull.clear();
      _splitter01.clear();
      _splitter32.clear();
    }

    bool QuadBandSplitter::processInput(float inputSample,
        float& outBand0, float& outBand1,
        float& outBand2, float& outBand3) {
      float b01, b32;
      if (!_splitterFull.processInput(inputSample, b01, b32)) {
        return false;
      }
      // Both of the lower splitters should return the same result
      bool hasSample = _splitter01.processInput(b01, outBand0, outBand1);
      _splitter32.processInput(b32, outBand3, outBand2);
      return hasSample;
    }

    int QuadBandSplitter::processInput(
        const float* inputSamples, int numInputSamples,
        FloatArray& outBand0, FloatArray& outBand1,
        FloatArray& outBand2, FloatArray& outBand3) {
      // Reserve space for expected output samples
      size_t expectedOutputs = numInputSamples / 4 + 1;
      outBand0.reserve(outBand0.size() + expectedOutputs);
      outBand1.reserve(outBand1.size() + expectedOutputs);
      outBand2.reserve(outBand2.size() + expectedOutputs);
      outBand3.reserve(outBand3.size() + expectedOutputs);

      // Process inputs, and append to outputs when available
      float b0, b1, b2, b3;
      int numOutputs = 0;
      for (int i=0; i<numInputSamples; ++i) {
        if (processInput(inputSamples[i], b0, b1, b2, b3)) {
          ++numOutputs;
          outBand0.push_back(b0);
          outBand1.push_back(b1);
          outBand2.push_back(b2);
          outBand3.push_back(b3);
        }
      }
      return numOutputs;
    }


#if 0
  void QuadBandSplitter::init(const FloatArray& halfCoefficients, float encodingScale) {
    _coefficients = Qmf::mirrorCoefficients(halfCoefficients, encodingScale);
    _numCoefficients = (int)_coefficients.size();
    _history = HistoryBuffer(_numCoefficients);
    _outputDelay = 0; //std::max(0, _numCoefficients - 2);
    clear();
  }

  void QuadBandSplitter::clear() {
    _history.clear();
  }

  bool QuadBandSplitter::splitSignal(
        float s0, float s1, float s2, float s3,
        float& outBand0, float& outBand1,
        float& outBand2, float& outBand3) {
    return false;
      /*
      FloatArray _coefficients;
      int _numCoefficients = 0;
      int _outputDelay = 0;
      HistoryBuffer _history;
*/
  }

  void QuadBandSplitter::splitSignal(
    const float* inputSignal, int numInputSamples,
    FloatArray& outBand0, FloatArray& outBand1,
    FloatArray& outBand2, FloatArray& outBand3,
    int& outNumInputSamplesConsumed,
    int& outNumOutputSamplesGenerated) {

    // Only process multiples of 4 samples
    int expectedOutputSamples = numInputSamples / 4;
    numInputSamples = (expectedOutputSamples * 4);
    outBand0.reserve(outBand0.size() + expectedOutputSamples);
    outBand1.reserve(outBand1.size() + expectedOutputSamples);
    outBand2.reserve(outBand2.size() + expectedOutputSamples);
    outBand3.reserve(outBand3.size() + expectedOutputSamples);
    outNumInputSamplesConsumed = numInputSamples;
    outNumOutputSamplesGenerated = 0;

    float b0, b1, b2, b3;
    for (int i=0; i<numInputSamples; i+=4) {
      if (splitSignal(
        inputSignal[i], inputSignal[i+1], inputSignal[i+2], inputSignal[i+3],
        b0, b1, b2, b3)) {
        ++outNumOutputSamplesGenerated;
        outBand0.push_back(b0);
        outBand1.push_back(b1);
        outBand2.push_back(b2);
        outBand3.push_back(b3);
      }
    }

    
  }
#endif
} // namespace
