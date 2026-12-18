#include "ArrayUtil.h"
#include "MathUtil.h"
#include <stdio.h>


FloatArray initArray(int n, const std::function<float(int i)>& fn) {
  FloatArray result(n);
  for (int i=0; i<n; ++i) {
    result[i] = fn(i);
  }
  return result;
}

FloatArray floatArrayFromInt16(const int16_t* values, size_t n) {
  FloatArray result(n);
  for (size_t i=0; i<n; ++i) {
    result[i] = static_cast<float>(values[i]);
  }
  return result;
}

void trimStart(FloatArray& values, size_t numToErase) {
  if (values.size() <= numToErase) {
    values.clear();
  } else {
    values.erase(values.begin(), values.begin() + numToErase);
  }
}

void setArrayZeroes(FloatArray& values) {
  memset(values.data(), 0, values.size()*sizeof(float));
}

void reverseArrayInPlace(float* values, int numValues) {
  int n = numValues / 2;
  for (int i=0; i<n; ++i) {
    std::swap(values[i], values[numValues-1-i]);
  }
}

void reverseArrayInPlace(FloatArray& values) {
  reverseArrayInPlace(values.data(), (int)values.size());
}

void multiplyArrays(const FloatArray& source1, const FloatArray& source2, FloatArray& target) {
  size_t n = std::min(source1.size(), source2.size());
  target.resize(n);
  for (size_t i=0; i<n; ++i) {
    target[i] = source1[i] * source2[i];
  }
}

FloatArray scaledArray(const FloatArray& values, float scale) {
  size_t n = values.size();
  FloatArray result(n);
  for (size_t i=0; i<n; ++i) {
    result[i] = values[i] * scale;
  }
  return result;
}

void scaleArrayInPlace(float* values, int numValues, float scale) {
  for (int i=0; i<numValues; ++i) {
    values[i] *= scale;
  }
}

void scaleArrayInPlace(FloatArray& values, float scale) {
  scaleArrayInPlace(values.data(), (int)values.size(), scale);
}

void scaleArrayInPlace(FloatArray& values, const FloatArray& scaleValues) {
  size_t n = std::min(values.size(), scaleValues.size());
  for (size_t i=0; i<n; ++i) {
    values[i] *= scaleValues[i];
  }
}

void scaleArrayInPlace(float* values, const float* scaleValues, int numValues) {
  for (int i=0; i<numValues; ++i) {
    values[i] *= scaleValues[i];
  }
}

void copyArrayValues(const float* source, float* target, int numValues) {
  for (int i=0; i<numValues; ++i) {
    target[i] = source[i];
  }
}

void copyArrayValues(const FloatArray& source, int sourceOffset,
  FloatArray& target, int targetOffset, int numValues) {
    copyArrayValues(&source[sourceOffset], &target[targetOffset], numValues);
}

void copyWindowedArrayValues(const float* source, const float* window, float* outTarget, int numValues) {
  for (int i=0; i<numValues; ++i) {
    outTarget[i] = source[i] * window[i];
  }
}



void copyAndZeroPad(const ByteArray& source, uint8_t* target, size_t targetSize) {
  memset(target, 0, targetSize);
  size_t copySize = std::min(source.size(), targetSize);
  memcpy(target, source.data(), copySize);
}


void addArrayValues(const float* source, float* target, int numValues) {
  for (int i=0; i<numValues; ++i) {
    target[i] += source[i];
  }
}

bool isClose(const FloatArray& a, const FloatArray& b, float tolerance, size_t maxValues) {
  size_t aSize = std::min(a.size(), maxValues);
  size_t bSize = std::min(b.size(), maxValues);
  if (aSize != bSize) {
    return false;
  }
  int n = (int)std::min(aSize, bSize);
  for (int i=0; i<n; ++i) {
    if (!isClose(a[i], b[i], tolerance)) {
      return false;
    }
  }
  return true;
}

bool isZero(const FloatArray& a) {
  for (float value : a) {
    if (value != 0.0f) {
      return false;
    }
  }
  return true;
}

float getRMSE(const FloatArray& a, const FloatArray& b) {
  int n = (int)std::min(a.size(), b.size());
  if (n == 0) {
    return 0.0f;
  }
  float sum = 0.0f;
  float inverseN = 1.0f / static_cast<float>(n);
  for (int i=0; i<n; ++i) {
    float e = b[i] - a[i];
    sum += inverseN * (e*e);
  }
  return sqrtf(sum);
}


float getMaxDifference(const FloatArray& a, const FloatArray& b) {
  int n = (int)std::min(a.size(), b.size());
  float result = 0.0f;
  for (int i=0; i<n; ++i) {
    result = std::max(result, std::abs(a[i]-b[i]));
  }
  return result;
}

float getMaxDifference(const FloatArray& a, const FloatArray& b, int offsetA, int offsetB) {
  int n = std::min((int)a.size() - offsetA, (int)b.size() - offsetB);
  float result = 0.0f;
  for (int i=0; i<n; ++i) {
    result = std::max(result, std::abs(a[offsetA+i] - b[offsetB+i]));
  }
  return result;
}

float getAbsMax(const FloatArray& values) {
  float result = 0.0f;
  for (float v : values) {
    result = std::max(result, std::abs(v));
  }
  return result;
}

float getAbsMin(const FloatArray& values) {
  float result = (values.empty() ? 0.0f : std::abs(values[0]));
  for (float v : values) {
    result = std::min(result, std::abs(v));
  }
  return result;
}

void printArray(const char* label, const float* values, int numValues) {
  printf("%s: ", label);
  for (int i=0; i<numValues; ++i) {
    printf("%s%g", (i==0?"":", "), values[i]);
  }
  printf("\n");
}

void printArray(const char* label, const FloatArray& values) {
  printArray(label, values.data(), (int)values.size());
}

void printBuffer(const std::vector<uint8_t>& buffer, size_t valuesPerLine) {
  size_t numBytes = buffer.size();
  for (size_t i=0; i<numBytes; ++i) {
    if (i!=0 && i%valuesPerLine==0) printf("\n");
    printf("%02x ", buffer[i]);
  }
  printf("\n");
}

void append(const float* source, FloatArray& target, size_t numValues) {
  if (numValues > 0) {
    size_t startSize = target.size();
    target.resize(startSize + numValues);
    memcpy(&target[startSize], source, numValues * sizeof(float));
  }
}

std::shared_ptr<ArrayPool> ArrayPool::_instance;

std::shared_ptr<ArrayPool> ArrayPool::create() {
  return std::shared_ptr<ArrayPool>(new ArrayPool());
}

std::shared_ptr<ArrayPool> ArrayPool::shared() {
  if (!_instance) {
    _instance = create();
  }
  return _instance;
}

void ArrayPool::release() {
  _instance.reset();
}

FloatArrayPtr ArrayPool::getFloats(std::size_t n) {
  return shared()->acquireFloats(n);
}

ByteArrayPtr ArrayPool::getBytes(std::size_t n) {
  return shared()->acquireBytes(n);
}

FloatArrayPtr ArrayPool::acquireFloats(std::size_t n) {
  // Each buffer holds a reference to its pool, so the pool outlives every buffer it handed out
  std::shared_ptr<ArrayPool> parentPool = shared_from_this();
  auto recycle = [parentPool, n](FloatArray* ptr) {
    parentPool->recycleFloats(n, ptr);
  };
  std::lock_guard<std::mutex> lock(_mutex);
  auto& stack = _floats[n];
  if (!stack.empty()) {
    auto arr = std::move(stack.top());
    stack.pop();
    return FloatArrayPtr(arr.release(), recycle);
  }
  return FloatArrayPtr(new FloatArray(n), recycle);
}

void ArrayPool::recycleFloats(std::size_t n, FloatArray* ptr) {
  std::lock_guard<std::mutex> lock(_mutex);
  _floats[n].emplace(ptr);
}

ByteArrayPtr ArrayPool::acquireBytes(std::size_t n) {
  std::shared_ptr<ArrayPool> parentPool = shared_from_this();
  auto recycle = [parentPool, n](ByteArray* ptr) {
    parentPool->recycleBytes(n, ptr);
  };
  std::lock_guard<std::mutex> lock(_mutex);
  auto& stack = _bytes[n];
  if (!stack.empty()) {
    auto arr = std::move(stack.top());
    stack.pop();
    return ByteArrayPtr(arr.release(), recycle);
  }
  return ByteArrayPtr(new ByteArray(n), recycle);
}

void ArrayPool::recycleBytes(std::size_t n, ByteArray* ptr) {
  std::lock_guard<std::mutex> lock(_mutex);
  _bytes[n].emplace(ptr);
}
