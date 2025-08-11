#include "Stopwatch.h"

Stopwatch::Stopwatch() {
  restart();
}

void Stopwatch::restart() {
  _startTime = std::chrono::high_resolution_clock::now();
}

double Stopwatch::getElapsedSeconds() const {
  auto now = std::chrono::high_resolution_clock::now();
  auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(now - _startTime);
  double seconds = static_cast<double>(elapsedUs.count()) / 1000000.0;
  return seconds;
}
