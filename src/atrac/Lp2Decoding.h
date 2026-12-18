#pragma once

#include <vector>
#include "util/ArrayUtil.h"

namespace Atrac3Decoding {

  // Decode a complete ATRAC3 LP2 stereo payload (the data chunk of an LP2 WAV file: interleaved
  // 192-byte left and right sound units) into PCM samples, entirely in memory.
  // @param atracData The LP2 payload. Any trailing partial 384-byte stereo block is ignored.
  // @param outChannels Set to 2 channels (left, right) of float samples in the signed 16-bit
  //   range (+/-32768), not yet rounded or clamped. See quantizeToInt16Range.
  // @return false if the payload has no complete stereo block
  bool decodeLp2Stereo(const ByteArray& atracData, std::vector<FloatArray>& outChannels);

  // Round and clamp samples in place to the values a signed 16-bit PCM WAV file would store, so
  // in-memory audio matches what the decoder writes to disk.
  void quantizeToInt16Range(FloatArray& samples);

} // namespace
