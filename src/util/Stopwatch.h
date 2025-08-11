#pragma once
#include <chrono>

class Stopwatch {
public:
  Stopwatch();
  void restart();
  double getElapsedSeconds() const;
private:
  std::chrono::steady_clock::time_point _startTime;
};
