#include "DCT.h"
#include "../util/ArrayUtil.h"
#include "../util/MathUtil.h"
#include "FFT.h"
#include <cmath>


namespace DCT {

  bool DCT2_Brute(const float* inputSignal, float* outputFrequencies, int N) {
    if (!isPowerOfTwo(N)) {
      return false;
    }
    const float piOverN = kPi / static_cast<float>(N);
    for (int outputIndex=0; outputIndex<N; ++outputIndex) {
      float sum = 0.0f;
      for (int inputIndex=0; inputIndex<N; ++inputIndex) {
        float scale = std::cosf(piOverN * (inputIndex+0.5f) * outputIndex);
        sum += inputSignal[inputIndex] * scale;
      }
      outputFrequencies[outputIndex] = sum;
    }
    return true;
  }

  bool DCT2_Inverse_Brute(const float* inputFrequencies, float* outputSignal, int N, float outputScale) {
    // Note: The DCT-III is the inverse of DCT-II, times a scale factor
    if (!isPowerOfTwo(N)) {
      return false;
    }

    // The inverse DCT2 is equal to the DCT3 times 2/N
    outputScale *= 2.0f / static_cast<float>(N);

    // The rest of the DCT2 inverse is the standard DCT3
    const float piOverN = kPi / static_cast<float>(N);
    float halfInput0 = 0.5f * inputFrequencies[0];
    for (int outputIndex=0; outputIndex<N; ++outputIndex) {
      float sum = halfInput0;
      for (int inputIndex=1; inputIndex<N; ++inputIndex) {
        float scale = std::cosf(piOverN * inputIndex * (outputIndex + 0.5f));
        sum += inputFrequencies[inputIndex] * scale;
      }
      outputSignal[outputIndex] = sum * outputScale;
    }
    return true;
  }

  bool DCT4_Brute(const float* inputSignal, float* outputFrequencies, int N, float outputScale) {
    const float piOverN = kPi / static_cast<float>(N);
    for (int outputIndex=0; outputIndex<N; ++outputIndex) {
      float sum = 0.0f;
      for (int inputIndex=0; inputIndex<N; ++inputIndex) {
        float scale = std::cosf(
          piOverN *
          (inputIndex+0.5f) *
          (outputIndex + 0.5f));
        sum += inputSignal[inputIndex] * scale;
      }
      outputFrequencies[outputIndex] = sum * outputScale;
    }
    return true;
  }

  bool MDCT_Brute(const float* inputSignal, int numInputs, float* outputFrequencies) {
    if (!isPowerOfTwo(numInputs)) {
      return false;
    }
    // for 2N input samples and N output frequencies
    const int numOutputs = numInputs / 2;
    const int N = numOutputs;
    const float piOverN =  kPi / N;

    for (int outIndex = 0; outIndex < numOutputs; ++outIndex) {
      float sum = 0.0f;
      const float tScale = piOverN * (outIndex + 0.5f);
      for (int inputIndex = 0; inputIndex < numInputs; ++inputIndex) {
        float scale = std::cosf(
          tScale *
          (inputIndex + 0.5f + numOutputs*0.5f)
        );
        sum += inputSignal[inputIndex] * scale;
      }
      outputFrequencies[outIndex] = sum;
    }
    return true;
  }

  bool MDCT_Fast(const float* inputSignal, int numInputs, float* outputFrequencies) {
    // inputs must be a power of 2 and multiple of 4
    if (!isPowerOfTwo(numInputs) || (numInputs & 3)) {
      return false;
    }

    const int numOutputs = numInputs / 2;
    const int fftSize = numInputs / 4;            // FFT size (complex) = N/4
    // TODO: static variables for the constants and imaginary buffers
    // Only reinitialize if size M changes
    // Pre/post-twiddle constants (see e.g., Opus/FFmpeg MDCT; overall scaling sqrt(2/M))
    const float omega        = kPi / numOutputs;           // π/M
    const float alpha        = kPi / (8.0f * numOutputs);  // π/(8M)
    const float twiddleScale = std::sqrt(std::sqrt(2.0f / numOutputs));         // used twice → overall sqrt(2/M)

    // TODO: only rebuild the table when the size changes. Or better, cache the table.
    // Build twiddle lookup for k = 0..L-1:
    static std::vector<float> cosTwiddle, sinTwiddle;
    cosTwiddle.resize(fftSize);
    sinTwiddle.resize(fftSize);
    for (int k = 0; k < fftSize; ++k) {
      float angle = omega * k + alpha;
      cosTwiddle[k]  = twiddleScale * std::cos(angle);
      sinTwiddle[k]  = twiddleScale * std::sin(angle);
    }

    // Prepare N/4 complex input for FFT
    static std::vector<float> re, im;
    re.resize(fftSize);
    im.resize(fftSize);

    // Helpful indices in the 2M (=N) input
    const int M2  = numOutputs / 2;        // = L = fftSize
    const int M32 = (3 * numOutputs) / 2;  // 3M/2
    const int M52 = (5 * numOutputs) / 2;  // 5M/2

    // Fold + pre-twiddle, becomes FFT input
    // Iterate n = 0,2,4,...,M-2 and map to k = n/2 in 0..L-1
    for (int n = 0; n < numOutputs; n += 2) {
      const int k = n >> 1; // 0..L-1
      float r0, i0;
      // TODO: split into two loops to remove the conditional
      if (n < M2) {
        // First half (n < M/2)
        // r0 = x[3M/2 - 1 - n] + x[3M/2 + n]
        // i0 = x[M/2 + n]      - x[M/2 - 1 - n]
        r0 = inputSignal[M32 - 1 - n] + inputSignal[M32 + n];
        i0 = inputSignal[M2 + n]      - inputSignal[M2 - 1 - n];
      } else {
        // Second half (n >= M/2)
        // r0 = x[3M/2 - 1 - n] - x[n - M/2]
        // i0 = x[M/2 + n]      + x[5M/2 - 1 - n]
        r0 = inputSignal[M32 - 1 - n] - inputSignal[n - M2];
        i0 = inputSignal[M2 + n]      + inputSignal[M52 - 1 - n];
      }

      
      // Complex pre-rotation:
      // Xr =  r0*c + i0*s
      // Xi =  i0*c - r0*s
      const float c = cosTwiddle[k];
      const float s = sinTwiddle[k];
      re[k] = r0 * c + i0 * s;
      im[k] = i0 * c - r0 * s;
    }

    // Run complex FFT of length L = N/4
    FFT::forwardFFT(re.data(), im.data(), fftSize, /*stride=*/1);

    // Post-twiddle + reorder into MDCT bins
    // Output bins are y[0..M-1]; we fill pairs: y[n], y[M-1-n] using k=n/2
    for (int n = 0; n < numOutputs; n += 2) {
        const int k = n >> 1;
        const float r0 = re[k];
        const float i0 = im[k];
        const float c  = cosTwiddle[k];
        const float s  = sinTwiddle[k];

        // y[n]       = -(r0*c + i0*s)
        // y[M-1 - n] = -(r0*s - i0*c)
        outputFrequencies[n]         = -(r0 * c + i0 * s);
        outputFrequencies[numOutputs - 1 - n] = -(r0 * s - i0 * c);
    }
    scaleArrayInPlace(outputFrequencies, numOutputs, 2.0f);
    return true;
  }

  bool MDCT_Inverse_Brute(
      const float* inputFrequencies, int numInputs, float* outputSignal, float outputScale) {
    const int N = numInputs;
    const float Nf = static_cast<float>(N);
    const int TwoN = N * 2;
    const float piOverN =  kPi / Nf;
    const float NPlus1Over2 = (Nf+1.0f) / 2.0f;

    for (int outputIndex = 0; outputIndex < TwoN; ++outputIndex) {
      float sum = 0.0f;
      for (int inputIndex = 0; inputIndex < N; ++inputIndex) {
        sum += inputFrequencies[inputIndex] * std::cos(
          piOverN *
          (outputIndex + NPlus1Over2) *
          (inputIndex + 0.5f));
      }
      outputSignal[outputIndex] = sum * outputScale;
    }
    return true;
  }

  bool MDCT_Inverse_Brute(const FloatArray& inputFrequencies, FloatArray& outputSignal, float outputScale) {
    outputSignal.resize(inputFrequencies.size() * 2);
    return MDCT_Inverse_Brute(inputFrequencies.data(), (int)inputFrequencies.size(),
      outputSignal.data(), outputScale);
  }


  // Note: For further research, MDCT can be calculated as an N/4 FFT
  // https://ccrma.stanford.edu/~bosse/proj/node28.html

  bool MDCT_Inverse_Fast(const float* inputFrequencies, int numInputs, float* outputSignal, float outputScale) {
    if (!isPowerOfTwo(numInputs)) {
      return false;
    }
    // Note: by convention, inputs index by [k] and outputs by [n]
    const int N = numInputs;
    const int nFFT = 2 * N; // The FFT backing the computation is larger than the MDCT

    // Prepare temporary real and imag arrays for a size 2N FFT.
    // Zero pad the second half (from N through 2N-1), and ensure they
    // are at least 2N size. In this case, we're actually sizing them to
    // exactly 2N, but that should not be a problem since all of our MDCT
    // calculations are the same size.
    // (Note: Not threadsafe due to static vectors)
    static std::vector<float> real(nFFT, 0.0f);
    static std::vector<float> imag(nFFT, 0.0f);
    real.assign(nFFT, 0.0f);
    imag.assign(nFFT,0.0f);

    // Preprocess: complex rotation of inputFrequencies
    const float minusPiOver2N = -kPi / (2.0f * N);
    for (int k = 0; k < N; ++k) {
      float theta = minusPiOver2N * (N+1) * k;
      real[k] = inputFrequencies[k] * std::cos(theta);
      imag[k] = inputFrequencies[k] * std::sin(theta);
    }

    // Perform FFT
    FFT::forwardFFT(real.data(), imag.data(), nFFT);

    // Postprocess: another complex rotation
    float twoOverN = 2.0f / static_cast<float>(N);
    outputScale *= (N/2); // Account for the FFT internal scaling
    for (int n = 0; n < nFFT; ++n) {
      float theta = minusPiOver2N * (0.5f + N / 2.0f + n);
      float x = (real[n] * std::cos(theta)) - (imag[n] * std::sin(theta));
      outputSignal[n] = outputScale * x * twoOverN;
    }
    return true;
  }

} // namespace DCT
