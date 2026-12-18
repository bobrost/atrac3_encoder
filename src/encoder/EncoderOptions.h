#pragma once

#include <string>
#include "../util/Logging.h"
#include "../util/CommandLineOptionsParser.h"
#include "psychoacoustics/PsychoacousticModel.h"
#include "psychoacoustics/DynamicMaskingModel.h"
#include "EncodingAlgorithms.h"

namespace Atrac3Encoding {

  struct EncoderOptions {
    bool parseCommandLineOptions(int argn, char** argv) {
      EncoderOptions& options = *this;
      CommandLineOptionsParser optionsParser;
      optionsParser.add({"-i","--input"}, options.inputFilename, "Select the input filename (a .wav file in uncompressed PCM format)");
      optionsParser.add({"-o","--output"}, options.outputFilename, "Select the output filename (a .wav file in ATRAC3 LP2 format)");
      optionsParser.add({"-q","--quiet"}, [&](){options.logLevel = LogLevel::None;}, "No logging");
      optionsParser.add({"--info"}, [&](){options.logLevel = LogLevel::Info;}, "Info level logging (default)");
      optionsParser.add({"-v","--verbose"}, [&](){options.logLevel = LogLevel::Verbose;}, "Verbose logging");
      optionsParser.add({"-d","--debug"}, [&](){options.logLevel = LogLevel::Debug;}, "Debug level logging (all log messages)");
      optionsParser.add({"--skip-encoding"}, [&](){options.skipEncoding = true;}, "Load the input file, but do not do any encoding");
      if (argn == 1 || !optionsParser.parse(argn, argv)) {
        optionsParser.printHelp();
        return false;
      }
      return true;
    }

    std::string inputFilename;
    std::string outputFilename;
    LogLevel logLevel = LogLevel::Info;
    bool skipEncoding = false;
    // Whether to choose each spectral block's quantization table with perceptual bit allocation
    // (true), or use the original constant table for every block, trimming high blocks to fit (false)
    bool useBitAllocation = true;
    // Cost weights for the perceptual bit allocation
    EncodingAlgorithms::BitAllocationOptions bitAllocation;
    // Analysis settings for the dynamic masking model (used for encoding and measuring)
    Psychoacoustics::DynamicMaskingModelOptions maskingModel;
    // The perceptual thresholds the bit allocation measures error against
    Psychoacoustics::PsychoacousticModelType psychoacousticModel =
      Psychoacoustics::PsychoacousticModelType::DynamicMasking;
    // The perceptual thresholds used when measuring the result (see measure). Kept separate from
    // psychoacousticModel, so encodings made with different models get scored the same way
    Psychoacoustics::PsychoacousticModelType measurementModel =
      Psychoacoustics::PsychoacousticModelType::DynamicMasking;
    // The assumed playback loudness, in dB SPL, of a full-scale sine wave. This places the
    // input's amplitudes on the physical scale used by the hearing and masking thresholds
    float fullScaleDbSpl = 96.0f;
    // Decode the encoded result in memory and report its perceptual error against the input
    bool measure = false;
    // If set, also write the full per-frame measurement data as JSON to this file (implies measure)
    std::string measureJsonFilename;

    // TODO: Psychoacoustics::Options psychoacousticOptions;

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
}
