#pragma once

#include <stddef.h>
#include <cstdint>
#include <vector>

// TODO: read a bitstream
class IBitstreamReader {
public:
  // @return The current offset of the stream, in full bytes read
  virtual size_t getByteOffset() const = 0;

  // @return Number of bits not yet read from the stream
  virtual size_t getRemainingBits() const = 0;

  // @return Whether the stream has at least the given number of bits remaining
  virtual bool hasRemainingBits(size_t minCount) const = 0;

  // Get the next single bit from the stream.
  // @return 0 or 1
  virtual int getBit() = 0;

  // Get a numBits-sized unsigned integer from the stream, in MSB order
  // @return Unsigned value
  virtual int getBits(size_t numBits) = 0;

  // Get a numBits-sized signed integer from the stream, encoded as 2's complement
  // @return Signed value
  virtual int getSignedBits(size_t numBits) = 0;

  // Get the next numBits values as a numBits-sized array of booleans
  virtual std::vector<bool> getBitArray(size_t numBits) = 0;

  // Try to get a numBits-sized unsigned value, first checking whether the stream
  // has enough bits available.
  // @param numBits Size of the integer to get
  // @param outTarget Will be written with the result if successful
  // @return Whether successful
  virtual bool tryGetBits(size_t numBits, int& outTarget) = 0;
  virtual bool tryGetBits(size_t numBits, uint8_t& outTarget) = 0;

};


// Interface to write bits to a stream
class IBitstreamWriter {
public:
  virtual ~IBitstreamWriter() = default;
  // @return The current offset of the stream, in full bytes read
  //virtual size_t getByteOffset() const = 0;

  // @return Total number of bits written to the stream
  virtual size_t getNumBitsWritten() const = 0;

  // Write a single bit to the stream
  // @param value 0 or non-zero
  virtual bool writeBit(int value) = 0;

  // Write a numBits-sized unsigned integer to the stream, in MSB order
  virtual bool writeBits(int value, size_t numBits) = 0;

  // Write a numBits-sized signed integer to the stream, encoded as 2's complement
  virtual bool writeSignedBits(int value, size_t numBits) = 0;

  // Write the boolean array as a sequence of bits
  virtual bool writeBitArray(const std::vector<bool>& values) = 0;

  // Flush any pending data
  virtual bool close() = 0;
};

// Reads bits in MSB order first.
class BitstreamReader : public IBitstreamReader {
  public:
    BitstreamReader(const std::vector<uint8_t>& content);
    BitstreamReader(const uint8_t* content, size_t contentSize);
    BitstreamReader(BitstreamReader&&) = default;
    BitstreamReader(const BitstreamReader&) = default;

    size_t getByteOffset() const override;
    size_t getRemainingBits() const override;
    bool hasRemainingBits(size_t minCount) const override;
    int getBit() override;
    int getBits(size_t numBits) override;
    int getSignedBits(size_t numBits) override;
    std::vector<bool> getBitArray(size_t numBits) override;

    bool tryGetBits(size_t numBits, int& outTarget) override;
    bool tryGetBits(size_t numBits, uint8_t& outTarget) override;

  private:
    int getBitInternal();

    const uint8_t* content = nullptr;
    size_t totalBitSize = 0;
    size_t bitReadOffset = 0;
};

// Interface to write bits to a byte stream. Appends to the current end of the buffer.
class BufferBitstreamWriter : public IBitstreamWriter {
public:
  BufferBitstreamWriter(std::vector<uint8_t>& targetBuffer);
  virtual ~BufferBitstreamWriter();

  // @return Total number of bits written to the stream
  virtual size_t getNumBitsWritten() const override;

  // Write a single bit to the stream
  // @param value 0 or non-zero
  virtual bool writeBit(int value) override;

  // Write a numBits-sized unsigned integer to the stream, in MSB order
  virtual bool writeBits(int value, size_t numBits) override;

  // Write a numBits-sized signed integer to the stream, encoded as 2's complement
  virtual bool writeSignedBits(int signedValue, size_t numBits) override;

  // Write the boolean array as a sequence of bits
  virtual bool writeBitArray(const std::vector<bool>& values) override;

  // Flush any pending data
  virtual bool close() override;

private:
  std::vector<uint8_t>& _targetBuffer;
  uint8_t _pendingByte = 0;
  int _pendingNumBits = 0;
  int _numBytesWritten = 0;
};
