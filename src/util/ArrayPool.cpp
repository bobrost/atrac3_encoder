#include "ArrayPool.h"

std::shared_ptr<ArrayPool> ArrayPool::create() {
  return std::shared_ptr<ArrayPool>(new ArrayPool());
}

FloatArrayPtr ArrayPool::get(std::size_t n) {
  std::lock_guard<std::mutex> lock(_mutex);
  auto& stack = _pool[n];
  auto parentPool = shared_from_this();
  if (!stack.empty()) {
    auto arr = std::move(stack.top());
    stack.pop();
    return FloatArrayPtr(arr.release(), [parentPool, n](FloatArray* ptr) {
      parentPool->recycle(n, ptr);
    });
  } else {
    return FloatArrayPtr(new FloatArray(n), [parentPool, n](FloatArray* ptr) {
      parentPool->recycle(n, ptr);
    });
  }
}

void ArrayPool::recycle(std::size_t n, FloatArray* ptr) {
  std::lock_guard<std::mutex> lock(_mutex);
  _pool[n].emplace(ptr);
}
