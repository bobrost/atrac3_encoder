#include "Lp2Decoding.h"
#include "AtracConstants.h"
#include "AtracFrame.h"
#include "AtracRender.h"
#include "io/Bitstream.h"
#include "io/WavFile.h"
#include "util/Logging.h"

namespace Atrac3Decoding {

  namespace {
    constexpr const char* kLogCategory = "Lp2Decoding";
  }

  bool decodeLp2Stereo(const ByteArray& atracData, std::vector<FloatArray>& outChannels) {
    constexpr int kNumChannels = 2;
    const int numStereoBlocks = static_cast<int>(atracData.size()) / Atrac3::kLP2BytesPerStereoBlock;
    outChannels.assign(kNumChannels, FloatArray());
    if (numStereoBlocks <= 0) {
      LogError(kLogCategory, "No complete LP2 stereo blocks to decode (%d bytes)", (int)atracData.size());
      return false;
    }

    Atrac3Frame::Parser parser;
    Atrac3Render::ChannelRenderState channelStates[kNumChannels];
    for (int ch = 0; ch < kNumChannels; ++ch) {
      // Each sound unit renders 1024 samples per channel
      outChannels[ch].reserve(static_cast<size_t>(numStereoBlocks) * 1024);
    }

    int numParseErrors = 0;
    for (int blockIndex = 0; blockIndex < numStereoBlocks; ++blockIndex) {
      for (int ch = 0; ch < kNumChannels; ++ch) {
        const size_t offset = static_cast<size_t>(blockIndex) * Atrac3::kLP2BytesPerStereoBlock
          + static_cast<size_t>(ch) * Atrac3::kLP2BytesPerSoundUnitChannel;
        BitstreamReader bitstream(&atracData[offset], Atrac3::kLP2BytesPerSoundUnitChannel);
        Atrac3Frame::SoundUnit soundUnit;
        if (parser.parseSoundUnit(bitstream, soundUnit) < 0) {
          // Matches the original decoder behavior: render whatever was parsed and continue
          ++numParseErrors;
        }
        Atrac3Render::ChannelRenderState& state = channelStates[ch];
        Atrac3Render::renderSoundUnit(state, soundUnit);
        FloatArray& out = outChannels[ch];
        out.insert(out.end(), state.outputPcm.begin(), state.outputPcm.end());
        state.outputPcm.clear();
      }
      if (blockIndex == numStereoBlocks - 1 || blockIndex % 20 == 0) {
        LogVerbose(kLogCategory, "Decoded frame %d / %d", blockIndex, numStereoBlocks);
      }
    }
    if (numParseErrors > 0) {
      LogWarning(kLogCategory, "%d sound units had parse errors", numParseErrors);
    }
    return true;
  }

  void quantizeToInt16Range(FloatArray& samples) {
    for (float& s : samples) {
      s = static_cast<float>(float16ToInt16Sample(s));
    }
  }

} // namespace
