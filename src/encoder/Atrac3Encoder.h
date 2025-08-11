#include "util/Logging.h"
#include "io/AudioSource.h"
#include "io/DataTarget.h"

#include "atrac/AtracConstants.h"
#include "Lp2Encoding.h" // TODO: reassess what I'm doing here
#include "PsychoacousticModel.h"

namespace Atrac3Encoder {

  struct EncoderOptions {
    std::string inputFilename;
    std::string outputFilename;
    LogLevel logLevel = LogLevel::Info;
    bool skipEncoding = false;

    /*
    TODO:
    input from stdin instead of a file?
    support input as wav, mp3, or flac
    output to stdout
    output to a non-WAV container?

    // (Advanced option) How many frames to encode forward, to calculate total
    // quality of a frame, including past and future influence.
    int forwardLookingTreeDepth = 1;

    // Whether to use asymmetric optimized encoding parameters for generally
    // better reconstruction quality
    bool qmfUseAsymmetricEncoding = false;

    // Whether to use gradient descent or linear algebra on each pair of
    // samples to try to optimize the signal reconstruction
    bool qmfPerSampleOptimization = false;

    // Number of gain compensation curve attempts to allow, to find the best one
    int maxGainControlAttempts = 0; // 0=disabled

    // Equivalent db(A) of full scale sample
    // LAME notes indicate gpsycho assumes 100 dB(A) default
    float psychoacousticFullScaleDBA = 100.0f;

    // TODO: Aggressiveness of psychoacoustic model; permissive vs restrictive temporal
    // and spatial (neighboring frequencies) masking. Additional dB of headroom for thresholds.
    // How quickly the masking decays, and how broadly it affect neighbor frequencies.

    // Whether the psychoacoustic model should allow stereo masking (i.e., sounds in
    // one ear can affect perception in the other)
      bool psychoacousticStereoMasking = false;
      */

  };
  
  class Encoder {
  public:
    Encoder(const EncoderOptions& options, IAudioSource* audioSource, IDataTarget* outputTarget);

    bool isEncodingComplete() const;

    // Process frames for all currently available sample data
    void processAvailableFrames();

    
  private:
    // Encoding state for an LP2 channel
    struct ChannelState {
      void init(const Atrac3::Atrac3Constants& constants);
      void appendInput(const float* samples, size_t numSamples);
      // @return Whether any output occurred
      bool processAvailableData();
      void finalize();

      //std::vector<Lp2EncodingAttempt> _attempts;
    //Atrac3::Atrac3Constants _constants;
    //EncoderOptions _options;
      Qmf::QuadBandSplitter _qmfSplitter;
      std::vector<FloatArray> _subbandStreams = {{},{},{},{}};
      std::vector<FloatArray> _prevRenderedSubbands;
      int _totalSamplesPerSubband = 0;
      int _numBlocksGenerated = 0;
    };

    ChannelState _left, _right;

    // Attempt to process a single frame
    // @return Whether progress happened
    bool processSingleLP2Frame();

    bool processLP2ChannelFrame(const FloatArray& inputSamples, ChannelState& ch);

    // TODO: serializeFrame() - serialize a single sound unit frame to bytes (384 LP2 or 192 LP4?)
    EncoderOptions _options;
    IAudioSource* _audioSource;
    IDataTarget* _outputTarget;




    Atrac3::Atrac3Constants _constants;
    //Lp2ChannelEncoder _left, _right;

    // std::vector<AudioUnit> _frames;
    size_t _sampleReadOffset = 0;
    std::vector<uint8_t> _outputBuffer;
    FloatArray _inputBuffer;
  };
  
  bool runEncoder(const EncoderOptions& options, const PcmStereoAudioDataReader& audioReader);


}
