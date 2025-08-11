#pragma once

#include "IO.h"

// An audio source, potentially with partial data as it streams in.
// The audio is implicitly converted to CD quality (44.1 kHz stereo),
// and floating point in +/- 15-bit range
class IAudioSource {
public:
  virtual ~IAudioSource() = default;

  // @return Whether the audio data is complete
  virtual bool isComplete() const = 0;

  // Number of samples loaded so far
  virtual size_t getNumSamplesPerChannel() const = 0;

  // Get a range of samples for either the left or right channel
  // @param channel 0 (left) or 1 (right)
  // @param startOffset Starting point in samples for this channel
  // @param numSamples Maximum number of samples to read for this channel
  // @param result The target buffer to fill. Should be numSamples large. Will be zero-padded if past the end
  // @return Number of valid samples read (excluding any zero padding)
  virtual size_t getChannelSamples(size_t channel, size_t startSample, float* result, size_t numSamples) const = 0;
};

// Support class to interpret 16-bit PCM audio data from a byte buffer
class PcmStereoAudioDataReader : public IAudioSource {
    private:
     const uint8_t* _data;
     IO::Endian _endian;
     size_t _numSamplesPerChannel;
    public:

  // TODO: Handle samplerate and mono->stereo conversion
  PcmStereoAudioDataReader(const uint8_t* data, size_t numBytes, IO::Endian endian)
    : _data(data), _endian(endian)
    , _numSamplesPerChannel(numBytes / 4) {}
    
  bool isComplete() const override {return true;}
  size_t getNumSamplesPerChannel() const override;
  
  // Get data converted from signed 16-bit integer to float (still in +/- 15-bit range)
  // @param channel 0 (left) or 1 (right)
  // @param startOffset Starting point in samples for this channel
  // @param numSamples Maximum number of samples to read for this channel
  // @param result The target buffer to fill. Should be numSamples large. Will be zero-padded if past the end
  // @return Number of samples read (excludes any zero padding)
  size_t getChannelSamples(size_t channel, size_t startSample, float* result, size_t numSamples) const override;

  size_t getChannelSamples(size_t channel, size_t startSample, int16_t* result, size_t numSamples) const;

  int16_t getSample(size_t channel, size_t sampleOffset) const;
   
};
