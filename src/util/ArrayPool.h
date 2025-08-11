#pragma once

#include <vector>
#include <unordered_map>
#include <stack>
#include <memory>
#include <cstddef>
#include <mutex>

#include "ArrayUtil.h" // for the FloatArray definition

using FloatArrayPtr = std::shared_ptr<FloatArray>;

// A memory pool of float buffers. When all shared references to a
// buffer have released, the buffer returns to the pool for later reuse.
// The pool is most efficient when repeatedly requesting buffers of
// consistent sizes.
class ArrayPool : public std::enable_shared_from_this<ArrayPool> {
  public:

    // Create a new ArrayPool, which may be used to get FloatArray buffers.
    // It will automatically delete itself once its shared pointer and all
    // of its created buffers have all released or gone out of scope.
    static std::shared_ptr<ArrayPool> create();

    // Get a buffer of the requested size. (This is threadsafe).
    // @param n Number of values in the buffer
    // @return A shared pointer to a buffer, which will automatically recycle
    //   back to the pool once all shared pointers have released.
    FloatArrayPtr get(std::size_t n);

  private:
    ArrayPool() = default;
    void recycle(std::size_t n, FloatArray* ptr);

    std::unordered_map<std::size_t, std::stack<std::unique_ptr<FloatArray>>> _pool;
    std::mutex _mutex;
};
