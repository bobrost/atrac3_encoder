#pragma once

#include "WavFile.h"

class IDataTarget {
public:
  virtual ~IDataTarget() = default;
  virtual size_t getNumBytesWritten() const = 0;
  virtual void write(const uint8_t* data, size_t numBytes) = 0;
};

class NullDataTarget : public IDataTarget {
public:
  size_t getNumBytesWritten() const override {return _totalNumBytes;}
  void write(const uint8_t* data, size_t numBytes) override { _totalNumBytes += numBytes; }
private:
  size_t _totalNumBytes = 0;
};

/*
class Lp2WavFileDataTarget : public IDataTarget {
public:
  Lp2WavFileDataTarget(const std::string& filename);
  virtual ~Lp2WavFileDataTarget();
  void write(const uint8_t* data, size_t numBytes) override;

};
*/