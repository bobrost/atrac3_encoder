#include "Lp2Encoding.h"

/*
void Lp2EncodingAttempt::start() {
  _state = State::NotStarted;
}
*/

Lp2ChannelEncoder::Lp2ChannelEncoder(Atrac3::Atrac3Constants& constants)
  : _constants(constants) {
  _qmfSplitter.init(_constants.qmfHalfCoefficients, Atrac3::kQmfEncodingScale);
}

void Lp2ChannelEncoder::appendInput(const FloatArray& inputAudioBuffer) {

  // TODO: apply input audio to qmf
  // while subbands have at least 2048 samples available, process, then remove 1024

  _totalSamplesPerSubband += _qmfSplitter.processInput(
    inputAudioBuffer.data(), inputAudioBuffer.size(),
    _subbandStreams[0], _subbandStreams[1],
    _subbandStreams[2], _subbandStreams[3]);
  while (attemptEncodeNextFrame()) {}
}

void Lp2ChannelEncoder::finalize(size_t totalInputSamplesPerChannel) {
  // Pad the total input samples to a multiple of 4
  totalInputSamplesPerChannel = (totalInputSamplesPerChannel+3)>>2<<2;

  // Subbands should be zero-padded to 1/4 of the total input size, then
  // to a multiple of 256 to ensure the last frame gets processed
  int targetSubbandSize = ((totalInputSamplesPerChannel/4)+255)>>8<<8;

  // Zero pad the subbands
  float zero = 0.0f;
  while (_totalSamplesPerSubband < targetSubbandSize) {
    _totalSamplesPerSubband += _qmfSplitter.processInput(
      &zero, 1,
      _subbandStreams[0], _subbandStreams[1],
      _subbandStreams[2], _subbandStreams[3]);
  }

  // Encode the last frames
  while (attemptEncodeNextFrame()){}
}

bool Lp2ChannelEncoder::attemptEncodeNextFrame() {
  if (_subbandStreams[0].size() < Atrac3::kNumSamplesPerSubband) {
    return false;
  }
  encodeNextFrame();
  ++_numBlocksGenerated;
  // Trim 256 samples from each subband to prepare for next frame
  for (FloatArray& band : _subbandStreams) {
    trimStart(band, 256);
  }

  // TODO
  return true;
}

void Lp2ChannelEncoder::encodeNextFrame() {
  /*
  TODO: generate one or more encoding attempts

  read 512 samples per subband stream (Atrac3::kNumSamplesPerSubband).
  (option) incorporate previous frame's render error into current frame subband input.
  (option) try to select gain compensation options:
  - apply prev frame curve
  - select single level for this curve first half, if any
  - select curve for second half, if any
  - may create multiple gain curves, including the empty curve
  enqueue at least one encoding attempt
  */
}

void Lp2ChannelEncoder::processAttempts() {
  // Process all incomplete attempts until complete.
  // These may enqueue
  for (size_t i=0; i<_attempts.size(); ++i) {
    while (!_attempts[i].isComplete()) {
      advanceAttempt(_attempts[i]);
    }
  }
  // while any attempts are incomplete, advance attempts
  // process all encoding attempts
}

void Lp2ChannelEncoder::advanceAttempt(Lp2EncodingAttempt& attempt) {
  // TODO perform next step for this attempt
  // possibly enqueue other derived attempts
}
