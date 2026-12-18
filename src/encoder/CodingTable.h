#pragma once

#include "util/HuffmanTable.h"


// A coding table that can encode all integer values between its min and max (inclusive)
class ICodingTable {
public:
  using Entry = HuffmanEntry; // TODO: make these types a single one. CodingEntry? Combine with Mantissa?

  virtual ~ICodingTable() = default;

  virtual int getMin() const {return _minValue;}
  virtual int getMax() const {return _maxValue;}
  virtual float getMaxQuantization() const {return _maxQuantization;}
  virtual float getInverseQuantization() const {return _inverseQuantization;}

  // Round and clamp the value to the nearest valid encoding value in this table
  // @return The nearest encoded value
  virtual Entry encodeWithRounding(float value) const = 0;

  // Encode a mantissa value known to exist in the table
  virtual Entry encode(int mantissa) const = 0;

protected:
  int _minValue = 0;
  int _maxValue = 0;
  float _maxQuantization = 0.0f;
  float _inverseQuantization = 0.0f;
};

class ConstantLengthCodingTable : public ICodingTable {
public:
  // @param numBits Between 
  ConstantLengthCodingTable(int numBits, float maxQuantization);
  Entry encodeWithRounding(float value) const override;
  Entry encode(int mantissa) const override;
private:
  int _numBits = 0;
};

class HuffmanCodingTable : public ICodingTable {
public:
  HuffmanCodingTable(const HuffmanTable& table);
  Entry encodeWithRounding(float value) const override;
  Entry encode(int mantissa) const override;
private:
  HuffmanTable _table;
};

// TODO: IndirectPairCodingTable ?
class VlcTable1IndirectCoding {
public:
  VlcTable1IndirectCoding(const HuffmanTable& table1, const std::vector<int>& vlcTable1Mantissas);

  // value1 and value2 must both be -1, 0, or 1
  ICodingTable::Entry encodePair(int value1, int value2) const;
  ICodingTable::Entry encodeWithRounding(float value1, float value2) const;
private:
  std::pair<int,int> _pairs[9];
  HuffmanTable _table1;
};
