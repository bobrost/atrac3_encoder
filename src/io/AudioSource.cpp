#include "AudioSource.h"

size_t PcmStereoAudioDataReader::getNumSamplesPerChannel() const {
  return _numSamplesPerChannel;
}

size_t PcmStereoAudioDataReader::getChannelSamples(
    size_t channel, size_t startSample, float* result, size_t numSamples) const {
  size_t numValidSamples = (startSample >= _numSamplesPerChannel ?
    0 : std::min(numSamples, _numSamplesPerChannel - startSample));
  for (size_t i=0; i<numSamples; ++i) {
    result[i] = getSample(channel, startSample+i);
  }
  return numValidSamples;
}
   
size_t PcmStereoAudioDataReader::getChannelSamples(
    size_t channel, size_t startSample, int16_t* result, size_t numSamples) const {
  size_t numValidSamples = (startSample >= _numSamplesPerChannel ?
    0 : std::min(numSamples, _numSamplesPerChannel - startSample));
  for (size_t i=0; i<numSamples; ++i) {
    result[i] = getSample(channel, startSample+i);
  }
  return numValidSamples;
}
   
int16_t PcmStereoAudioDataReader::getSample(size_t channel, size_t sampleOffset) const {
  return (sampleOffset >= _numSamplesPerChannel ? 0 :
    IO::readInt16(_endian, _data, sampleOffset*4 + channel*2));
}
