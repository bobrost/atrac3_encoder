#include "TestRunner.h"
#include "util/ArrayUtil.h"
#include "audio/QMF.h"
#include "atrac/AtracConstants.h"
#include "TestData.h"
#include <cmath>

namespace {
  constexpr float kTolerance = 0.0001f; // the precision we have from outputting the known qmf values

  TestResult testKnownQmfStep() {
    // Set up the known input and output values (48 samples per input array)
    FloatArray lowpass, highpass;
    for (int i=0; i<48; ++i) {
      lowpass.push_back(std::sinf(i*0.1f));
      highpass.push_back(std::cosf(i*0.021f));
    }
    FloatArray knownOutput = { // 96 samples
      0.000029f, -0.000184f, 0.000139f, 0.000400f, -0.000360f, -0.001264f, 0.000716f, 0.002676f,
      -0.000921f, -0.005477f, 0.000679f, 0.009639f, 0.000737f, -0.016240f, -0.004265f, 0.025548f,
      0.011756f, -0.039968f, -0.027008f, 0.064528f, 0.062806f, -0.127528f, -0.207460f, 0.787796f,
      -1.115605f, 1.131432f, -0.803671f, 1.148974f, -0.819833f, 1.280418f, -0.650084f, 1.359252f,
      -0.601558f, 1.452955f, -0.482009f, 1.537095f, -0.412282f, 1.613962f, -0.322284f, 1.687076f,
      -0.251817f, 1.750313f, -0.182075f, 1.806869f, -0.122359f, 1.854175f, -0.069904f, 1.892334f,
      -0.026239f, 1.920874f, 0.008452f, 1.939431f, 0.033876f, 1.947764f, 0.049836f, 1.945731f,
      0.056233f, 1.933291f, 0.053070f, 1.910498f, 0.040445f, 1.877511f, 0.018559f, 1.834584f,
      -0.012293f, 1.782067f, -0.051722f, 1.720402f, -0.099249f, 1.650119f, -0.154310f, 1.571828f,
      -0.216264f, 1.486220f, -0.284396f, 1.394051f, -0.357925f, 1.296140f, -0.436013f, 1.193362f,
      -0.517773f, 1.086633f, -0.602278f, 0.976910f, -0.688569f, 0.865171f, -0.775669f, 0.752415f,
      -0.862583f, 0.639647f, -0.948322f, 0.527866f, -1.031901f, 0.418062f, -1.112354f, 0.311198f
    };

    Atrac3::Atrac3Constants constants;
    FloatArray coefficients = Qmf::mirrorCoefficients(constants.qmfHalfCoefficients, 2.0f);
    HistoryBuffer history;

    FloatArray output;
    Qmf::qmfCombineUpsample(coefficients, lowpass, highpass, history, output);
    /*
    printf("expected: %f, %f, %f, %f, %f, %f, %f, %f\n",
      knownOutput[0], knownOutput[1], knownOutput[2], knownOutput[3],
      knownOutput[4], knownOutput[5], knownOutput[6], knownOutput[7]);
    printf("actual:   %f, %f, %f, %f, %f, %f, %f, %f\n",
      output[0], output[1], output[2], output[3],
      output[4], output[5], output[6], output[7]);
    printf("\n\n");
    */


    return isClose(output, knownOutput, kTolerance);

  }


  /*
  // To downsample, step currentInputIndex by 2
  // @param inputOffset The last sample index, should be at least 48
  function qmfSplitSample(
  coefficients:number[], inputHistory:number[], inputOffset:number)
  :{lowpass:number, highpass:number} {
  const n:number = coefficients.length;
  let evenDotProduct:number = 0;
  for (let i=0; i<n; i+=2) {
    evenDotProduct += inputHistory[inputOffset-i] * coefficients[i];
  }
  let oddDotProduct:number = 0;
  for (let i=1; i<n; i+=2) {
    oddDotProduct += inputHistory[inputOffset-i] * coefficients[i];
  }
  return {
    lowpass:(evenDotProduct + oddDotProduct),
    highpass:(evenDotProduct - oddDotProduct)
  };
}
*/

/*
    public append(sample:number):void {
      this.history.push(sample);
      const n:number = this.history.length;
      const nc:number = this.coefficients.length;
      // Stepping the calculation by every 2 input samples lets us
      // decimate the output
      if (n % 2 != 0) {
        return;
      }

      // calculate even and odd sparse dot products to get the
      // low and high pass output samples
      const even:number = sparseDotProduct(
        this.coefficients, 0, 2,
        this.history, n-2, -2, nc/2);
      const odd:number = sparseDotProduct(
        this.coefficients, 1, 2,
        this.history, n-3, -2, nc/2);

      this.lowpass.push(even + odd);
      this.highpass.push(even - odd);
    }
      */



  TestResult testQmfSplitting() {
    // Use known data from one of the QMF decoding stages in our test data. This is a
    // frame with reasonable amplitude in subband0, multiplied by 32768 for 16-bit scale.
    // Since we know the source low and high bands and the resulting output for decoding,
    // we should be able to reverse the process to verify splitting.
    FloatArray kKnownCombined = floatArrayFromInt16(TestData::kKnownQmfCombined, 512);
    FloatArray kKnownLow = floatArrayFromInt16(TestData::kKnownQmfLow, 256);
    FloatArray kKnownHigh = floatArrayFromInt16(TestData::kKnownQmfHigh, 256);

    // Prepare the QMF coefficients (length 48)
    Atrac3::Atrac3Constants constants;
    FloatArray coefficients = Qmf::mirrorCoefficients(constants.qmfHalfCoefficients, Atrac3::kQmfEncodingScale);

    // Perform the split-downsample to obtain lowpass and highpass subbands
    HistoryBuffer history;
    FloatArray subbandLow, subbandHigh;
    for (size_t i=0; i<kKnownCombined.size()-1; i+=2) {
      float low, high;
      Qmf::qmfSplitDownsample(coefficients, kKnownCombined[i], kKnownCombined[i+1], history, low, high);
      subbandLow.push_back(low);
      subbandHigh.push_back(high);
    }
    // Skip the first 23 samples at the beginning of each subband, due to QMF output delay
    // (numCoefficents-2) and downsampling (divide by 2).
    subbandLow.erase(subbandLow.begin(), subbandLow.begin()+23);
    subbandHigh.erase(subbandHigh.begin(), subbandHigh.begin()+23);

    // Because of integer rounding in the test data and the non-perfect reconstruction
    // of a QMF, we have to allow for a few sample values of error.
    constexpr float kMaxError = 3.0f; // generally expect 1-3
    constexpr float kMaxRMSE = 1.0f; // generally expect 0.75
    float error1 = getMaxDifference(kKnownLow, subbandLow);
    float rmse1 = getRMSE(kKnownLow, subbandLow);
    float error2 = getMaxDifference(kKnownHigh, subbandHigh);
    float rmse2 = getRMSE(kKnownHigh, subbandHigh);
    // printf("error1 %f, rMSE1 %f, error2 %f, rMSE2 %f\n", error1, rmse1, error2, rmse2);
    return (error1 < kMaxError && rmse1 < kMaxRMSE &&
      error2 < kMaxError && rmse2 < kMaxRMSE);
  }

  TestResult testDownsamplingSplitter() {
    // Use known data from one of the QMF decoding stages in our test data.
    FloatArray kKnownCombined = floatArrayFromInt16(TestData::kKnownQmfCombined, 512);
    FloatArray kKnownLow = floatArrayFromInt16(TestData::kKnownQmfLow, 256);
    FloatArray kKnownHigh = floatArrayFromInt16(TestData::kKnownQmfHigh, 256);

    // Perform the split-downsample to obtain lowpass and highpass subbands
    Atrac3::Atrac3Constants constants;
    Qmf::DownsamplingSplitter splitter;
    splitter.init(constants.qmfHalfCoefficients, Atrac3::kQmfEncodingScale);
    FloatArray subbandLow, subbandHigh;
    for (size_t i=0; i<kKnownCombined.size()-1; ++i) {
      float low, high;
      if (splitter.processInput(kKnownCombined[i], low, high)) {
        subbandLow.push_back(low);
        subbandHigh.push_back(high);
      }
    }

    // Because of integer rounding in the test data and the non-perfect reconstruction
    // of a QMF, we have to allow for a few sample values of error.
    constexpr float kMaxError = 3.0f; // generally expect 1-3
    constexpr float kMaxRMSE = 1.0f; // generally expect 0.75
    float error1 = getMaxDifference(kKnownLow, subbandLow);
    float rmse1 = getRMSE(kKnownLow, subbandLow);
    float error2 = getMaxDifference(kKnownHigh, subbandHigh);
    float rmse2 = getRMSE(kKnownHigh, subbandHigh);
    // printf("error1 %f, rMSE1 %f, error2 %f, rMSE2 %f\n", error1, rmse1, error2, rmse2);
    return (error1 < kMaxError && rmse1 < kMaxRMSE &&
      error2 < kMaxError && rmse2 < kMaxRMSE);
  }


  TestResult testDownsamplingSplitter2x() {
    Atrac3::Atrac3Constants constants;
    Qmf::DownsamplingSplitter splitterFull;
    Qmf::DownsamplingSplitter splitterLow;
    Qmf::DownsamplingSplitter splitterHigh;
    splitterFull.init(constants.qmfHalfCoefficients, Atrac3::kQmfEncodingScale);
    splitterLow.init(constants.qmfHalfCoefficients, Atrac3::kQmfEncodingScale);
    splitterHigh.init(constants.qmfHalfCoefficients, Atrac3::kQmfEncodingScale);

    FloatArray input = floatArrayFromInt16(TestData::kKnownQmfBand0132, 1024);
    FloatArray band0, band1, band2, band3;
    FloatArray band01, band32;

    float b01, b32;
    float b0, b1, b2, b3;
    for (float sample : input) {
      if (splitterFull.processInput(sample, b01, b32)) {
        band01.push_back(b01);
        band32.push_back(b32);
        if (splitterLow.processInput(b01, b0, b1)) {
          band0.push_back(b0);
          band1.push_back(b1);
        }
        if (splitterHigh.processInput(b32, b3, b2)) {
          band2.push_back(b2);
          band3.push_back(b3);
        }
      }
    }
    constexpr float kTolerance = 1.0f;
    size_t numValues = 256-46;
    return (
      isClose(band0, floatArrayFromInt16(TestData::kKnownQmfBand0,256), kTolerance, numValues) &&
      isClose(band1, floatArrayFromInt16(TestData::kKnownQmfBand1,256), kTolerance, numValues) &&
      isClose(band2, floatArrayFromInt16(TestData::kKnownQmfBand2,256), kTolerance, numValues) &&
      isClose(band3, floatArrayFromInt16(TestData::kKnownQmfBand3,256), kTolerance, numValues));
  }


  TestResult testQmfQuadBandSplitter() {
    Atrac3::Atrac3Constants constants;
    Qmf::QuadBandSplitter splitter;
    splitter.init(constants.qmfHalfCoefficients, Atrac3::kQmfEncodingScale);
    FloatArray band0, band1, band2, band3;

    constexpr int kQuadBandDelay = 35; // 23 + 12 for the two output stages?
    constexpr int kNumExpectedOutputs = 256 - kQuadBandDelay;
    FloatArray input = floatArrayFromInt16(TestData::kKnownQmfBand0132, 1024);
    int numOutputs = splitter.processInput(input.data(), input.size(), band0, band1, band2, band3);
    //printf("numOutputs = %d\n", numOutputs);
    if (numOutputs != kNumExpectedOutputs) {
      return false;
    }
    constexpr float kTolerance = 1.0f; // a tolerance between 1 and 3 is reasonable, depending on the input
    return (
      isClose(band0, floatArrayFromInt16(TestData::kKnownQmfBand0,256), kTolerance, kNumExpectedOutputs) &&
      isClose(band1, floatArrayFromInt16(TestData::kKnownQmfBand1,256), kTolerance, kNumExpectedOutputs) &&
      isClose(band2, floatArrayFromInt16(TestData::kKnownQmfBand2,256), kTolerance, kNumExpectedOutputs) &&
      isClose(band3, floatArrayFromInt16(TestData::kKnownQmfBand3,256), kTolerance, kNumExpectedOutputs));

  }

}

void addQmfTests(TestRunner& runner) {
  runner.add("QMF decode should match known data", testKnownQmfStep);
  runner.add("QMF split should reproduce known data", testQmfSplitting);
  runner.add("QMF downsampling splitter should reproduce known data", testDownsamplingSplitter);
  runner.add("QMF repeated splitting should reproduce known data", testDownsamplingSplitter2x);
  runner.add("QMF quadband split should reproduce known data", testQmfQuadBandSplitter);

}
