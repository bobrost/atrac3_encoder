#pragma once

#include "atrac/AtracFrame.h"
#include "EncoderSupport.h"
#include "audio/QMF.h"

class Lp2EncodingAttempt {
  public:

    // Each state is the next step for this attempt to perform. When processing
    // an attempt in a given state, the processing step must complete that state
    // before returning and be ready for the next state. Any additionally enqueued
    // derivative attempts must have also completed that state and be set to
    // perform the next state.
    enum class State {
      NotStarted = 0,

      // (optional)  Mix the previous rendered and current input QMF subbands,
      // determine the error from their mix, and incorporate error correction
      // into this frame's input subbands.
      ResidualErrorCorrection,

      // Get the per-frequency thresholds from the psychoacoustic model,
      // including both absolute hearing and dynamically masked threshold
      // amplitudes.
      Psychoacoustics,

      // Gain compensation:
      // - apply prev frame curve to the 1st half of the input
      // - (optional) select single level for this curve first half, if any
      // - (optional) select gain compensation curve for 2nd half of this frame
      // - (optional) may create multiple gain curve attempts, including empty
      SelectGainCompensation,

      // MDCT: Calculate the 1024-point spectrum, with odd band reversal
      PerformMDCT,

      // (optional) Select tonal component groups within the spectrum
      SelectTonalGroups,

      // Encode spectrum, trying to fill remaining bit budget
      // - (optional) Select how many subbands to encode in this frame,
      //   may affect the tonal groups encoding
      // - (optional) Select various approaches (CLC, VLC, 0-table)
      // - (optional) Reserve some bit budget for final correction step
      EncodeSpectralBands,

      // Calculate various forms of both perceptual and empirical quality,
      // (spectrum dB, rendered PCM rMSE) for both debugging and best
      // encoding attempt selection.
      CalculateQuality,

      // Frame encoding succeeded
      Complete,

      // Frame encoding failed or does not meet quality requirements
      Abandoned,
    };
  // TODO: shared_ptr buffers from recycling pool

    bool isComplete() const {return (_state >= State::Complete);}

    void advance();

  private:
    struct GainCompensation {
      // Gain compensation used during this attempt
      // (2nd half of this frame, 1st half of next)
      Atrac3Frame::GainDataPointArray data;
      // The rendered gain compensation
      FloatArray curve;
    };
    struct Subband {
      FloatArray prevRendered; // previous frame's rendered subband, if any
      FloatArray prevGainCurve; // previous frame's gain curve, if any
      FloatArray unwindowedInput; // 512 samples of input stream

      // The input windowed subband from the QMF
      FloatArray windowedInput;
      GainCompensation gain; // TODO: shared_ptr for whether gain is included
    };

    // int remainingBitsAvailable
    std::vector<Subband> _bands = {{},{},{},{}};
    State _state = State::NotStarted;


    EncoderSupport::GainCompensationEncoding _gainCompensation;
    EncoderSupport::TonalGroupsEncoding _tonalGroups;
    EncoderSupport::SpectrumEncoding _spectrum;

};



class Lp2ChannelEncoder {
  public:
  // TODO: pass options
    Lp2ChannelEncoder(Atrac3::Atrac3Constants& constants);

    // add additional
    void appendInput(const FloatArray& inputAudioBuffer);

    void finalize(size_t totalInputSamplesPerChannel);

    int getNumFramesEncoded() const {return _numBlocksGenerated;}

    private:

    bool attemptEncodeNextFrame();

    void encodeNextFrame();
    void processAttempts();
    void advanceAttempt(Lp2EncodingAttempt& attempt);

    std::vector<Lp2EncodingAttempt> _attempts;

    Atrac3::Atrac3Constants _constants;
    //EncoderOptions _options;
    Qmf::QuadBandSplitter _qmfSplitter;
    std::vector<FloatArray> _subbandStreams = {{},{},{},{}};
    std::vector<FloatArray> _prevRenderedSubbands;
    int _totalSamplesPerSubband = 0;
    int _numBlocksGenerated = 0;
};
