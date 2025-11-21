#pragma once

#include <map>
#include <vector>
#include "io/Bitstream.h"

struct HuffmanEntry {
  int numBits; // number of bits
  int bitCode; // bitcode for the entry
  int value; // output value symbol
};

class HuffmanTable {
public:
  HuffmanTable() = default;
  HuffmanTable(const std::vector<HuffmanEntry>& entries);

  const std::vector<HuffmanEntry>& getEntries() const { return _entries;}

  void init(const std::vector<HuffmanEntry>& entries);
  bool contains(int code, int numBits, int& resultValue) const;

  bool readCode(IBitstreamReader& bitstream, int& outResult) const;
  int readCode(IBitstreamReader& bitstream) const;

  // Read consecutive values, and resize and fill the result array.
  // @return Whether all values were read successfully
  bool readCodes(IBitstreamReader& bitstream, int numCodes, std::vector<int>& result) const;

  const HuffmanEntry* encode(int value) const;
private:
  // numBits -> bitCode -> value
  std::map<int, std::map<int, int>> _values;
  std::vector<HuffmanEntry> _entries;
  std::map<int, HuffmanEntry> _valueToEntry;
};
