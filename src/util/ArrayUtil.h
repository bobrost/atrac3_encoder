#pragma once

#include <vector>
#include <functional>
#include <stack>
#include <mutex>
#include <unordered_map>


using FloatArray = std::vector<float>;
using ByteArray = std::vector<uint8_t>;

FloatArray initArray(int n, const std::function<float(int i)>& fn);
FloatArray floatArrayFromInt16(const int16_t* values, size_t n);

void trimStart(FloatArray& values, size_t numToErase);

// Resize and zero out an array
void setArrayZeroes(FloatArray& values);

void reverseArrayInPlace(float* values, int numValues);
void reverseArrayInPlace(FloatArray& values);

void multiplyArrays(const FloatArray& source1, const FloatArray& source2, FloatArray& target);

FloatArray scaledArray(const FloatArray& values, float scale);

void scaleArrayInPlace(float* values, int numValues, float scale);
void scaleArrayInPlace(FloatArray& values, float scale);
void scaleArrayInPlace(FloatArray& values, const FloatArray& scaleValues);
void scaleArrayInPlace(float* values, const float* scaleValues, int numValues);

void copyArrayValues(const float* source, float* target, int numValues);
void copyArrayValues(const FloatArray& source, int sourceOffset,
  FloatArray& target, int targetOffset, int numValues);
void copyWindowedArrayValues(const float* source, const float* window, float* outTarget, int numValues);

void copyAndZeroPad(const ByteArray& source, uint8_t* target, size_t targetSize);

void addArrayValues(const float* source, float* target, int numValues);

bool isClose(const FloatArray& a, const FloatArray& b, float tolerance, size_t maxValues=~0);

bool isZero(const FloatArray& a);

float getRMSE(const FloatArray& a, const FloatArray& b);

float getMaxDifference(const FloatArray& a, const FloatArray& b);
float getAbsMax(const FloatArray& values);
float getAbsMin(const FloatArray& values);

float getMaxDifference(const FloatArray& a, const FloatArray& b, int offsetA, int offsetB);

void printArray(const char* label, const float* values, int numValues);
void printArray(const char* label, const FloatArray& values);
void printBuffer(const ByteArray& buffer, size_t valuesPerLine=16);

void append(const float* source, FloatArray& target, size_t numValues);

// Circular buffer for sample history
class HistoryBuffer {
public:
  HistoryBuffer(int historySize = 100) {
    _n = std::max(1, historySize);
    _values.assign(_n, 0.0f);
  }
  HistoryBuffer(const HistoryBuffer&) = default;
  HistoryBuffer& operator=(const HistoryBuffer&) = default;

  void clear() {
    _values.assign(_n, 0.0f);
    _offset = 0;
  }

  void append(float value) {
    _values[_offset] = value;
    _offset = (_offset+1) % _n;
  }

  // @param index Index where 0 is the "current" invalid value, -1 is the most
  //   recently appended sample, and negative numbers are valid
  float operator[](int index) const {
    return ((index >= 0 || index < -_n) ? 0.0f :
      _values[ (_offset+_n+index)%_n]);
  }

private:
  int _n=0;
  int _offset = 0;
  std::vector<float> _values;
};


using FloatArrayPtr = std::shared_ptr<FloatArray>;
using ByteArrayPtr = std::shared_ptr<ByteArray>;

// A memory pool of float buffers. When all shared references to a buffer have
// been released, the buffer automatically returns to the pool for later reuse.
// The pool is most efficient when repeatedly requesting buffers of consistent sizes.
class ArrayPool { //: public std::enable_shared_from_this<ArrayPool> {
  public:
    //static void init();
    static void release();

    // Create a new ArrayPool, which may be used to get FloatArray buffers.
    // It will automatically delete itself once its shared pointer and all
    // of its created buffers have all released or gone out of scope.
    //static std::shared_ptr<ArrayPool> create();

    // Get a float buffer of the requested size. (Threadsafe).
    // @param n Number of values in the buffer
    // @return A shared pointer to a buffer, which will automatically recycle
    //   back to the pool once all shared pointers have released.
    static FloatArrayPtr getFloats(std::size_t n);

    // Get a byte buffer of the requested size. (Threadsafe)
    // @param n Number of bytes in the buffer
    // @return A shared pointer to a buffer, which will automatically recycle
    //   back to the pool once all shared pointers have released.
    static ByteArrayPtr getBytes(std::size_t n);

  private:
    static std::shared_ptr<ArrayPool> getInstance();
    static std::shared_ptr<ArrayPool> _instance;

    ArrayPool() = default;
    void recycleFloats(std::size_t n, FloatArray* ptr);
    void recycleBytes(std::size_t n, ByteArray* ptr);

    std::unordered_map<std::size_t, std::stack<std::unique_ptr<FloatArray>>> _floats;
    std::unordered_map<std::size_t, std::stack<std::unique_ptr<ByteArray>>> _bytes;
    std::mutex _mutex;
};
