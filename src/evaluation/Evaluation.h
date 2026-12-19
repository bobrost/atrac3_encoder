#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include "util/ArrayUtil.h"
#include "psychoacoustics/PsychoacousticModel.h"
#include <memory>

namespace Evaluation {

  // Calculate the root mean squared (like rMSE relative to 0) for a range of values
  float getRootMeanSquared(const float* values, int startOffset, int numValues);



  // Options controlling how two WAV files are compared, see compareWavFiles()
  struct PerceptualComparisonOptions {
    // Size (in samples) of each FFT analysis frame
    int fftSize = 512;
    // Fraction of each frame that overlaps with the next, e.g. 0.5 = 50% overlap
    float overlapFraction = 0.5f;
    // Delay of the encoded audio relative to the source, in samples: source sample i is compared
    // with encoded sample i + encodedDelaySamples (negative if the encoded audio is early).
    // Decoders often add a delay, which a frame-by-frame comparison must undo
    int encodedDelaySamples = 0;
    // If true, find the delay automatically (see findEncodedDelay) instead of using encodedDelaySamples
    bool autoAlign = false;
    // Largest delay, in samples either way, that autoAlign searches
    int maxAutoAlignSamples = 8192;
    // If true, each FramePerceptualError also retains its per-bin source/encoded dB SPL
    // spectrums and per-bin error array (needed to write out full JSON detail via
    // writeComparisonResultJson). Costs significant memory for long files.
    bool storePerBinSpectrums = false;
  };

  // Result of analyzing a single overlapped analysis frame
  struct FramePerceptualError {
    int frameIndex = 0;
    // Offset, in samples, of the start of this frame within the (shorter) source audio
    size_t startSample = 0;
    // rMSE, in decibels, of the per-frequency-bin perceptual error for this frame
    // (averaged across channels). 0 means the frame error is entirely below the threshold of hearing.
    float rmseDb = 0.0f;

    // PEAQ-style measures for this frame (see PerceptualComparisonResult), averaged across channels:
    // Noise-to-mask ratio, in dB, averaged (as energy ratios) over quarter-Bark bands
    float noiseToMaskDb = 0.0f;
    // Fraction of channels (0, 0.5 or 1 for stereo) whose worst band is audibly distorted
    float distortedFraction = 0.0f;
    // Audible bandwidth, in Hz, of the source and of the encoded audio, averaged over the channels
    // where the source reaches past kMinMeasuredBandwidthHz; 0 if no channel does (frame not counted)
    float referenceBandwidthHz = 0.0f;
    float bandwidthHz = 0.0f;

    // Per-bin data, only populated when PerceptualComparisonOptions::storePerBinSpectrums is true.
    // Each is sized (fftSize/2 + 1), averaged across channels: the source, encoded, and
    // threshold levels in dB SPL, and the error above the threshold in dB.
    FloatArray sourceDbSpl;
    FloatArray encodedDbSpl;
    FloatArray thresholdDbSpl;
    FloatArray errorDb;
  };

  // Full result of comparing a lossless and lossy WAV file
  struct PerceptualComparisonResult {
    uint32_t sampleRate = 0;
    uint16_t numChannels = 0;
    // Number of samples actually analyzed (the overlap of the two signals, after the delay)
    size_t numSamplesAnalyzed = 0;
    // The delay of the encoded audio that was compensated for (see encodedDelaySamples)
    int encodedDelaySamples = 0;
    // Whether the encoded audio is polarity inverted (found by autoAlign; it doesn't affect the
    // score, which compares magnitudes)
    bool isEncodedInverted = false;
    PerceptualComparisonOptions options;
    // Number of samples between the start of consecutive analysis frames
    int hopSize = 0;
    // Center frequency, in Hz, of each FFT bin (size fftSize/2 + 1)
    FloatArray frequenciesHz;
    // Name of the psychoacoustic model that supplied the thresholds
    std::string modelName;
    // The playback loudness, in dB SPL, of a full-scale sine wave (from the model's calibration)
    float fullScaleDbSpl = 0.0f;
    // Absolute threshold of hearing, in dB SPL, for each FFT bin (size fftSize/2 + 1). The
    // thresholds each frame was measured against may be higher (see FramePerceptualError)
    FloatArray thresholdDbSpl;
    std::vector<FramePerceptualError> frames;
    // rMSE, in decibels, of every frame's rmseDb across the whole comparison
    float overallRmseDb = 0.0f;

    // Measures modeled on PEAQ (ITU-R BS.1387) model output variables, which track listening tests
    // better than overallRmseDb. Each frame's spectrum is grouped into quarter-Bark bands from 80 Hz
    // to 18 kHz, and each band's noise-to-mask ratio is its noise energy (the magnitude difference
    // between source and encoded) over its masking threshold energy. Bands, not FFT bins, are
    // averaged, so each critical band counts equally: with linear bins, the top half of the
    // spectrum would dominate.
    //
    // Total noise-to-mask ratio, in dB (PEAQ's TotalNMR): the energy average over every frame and
    // band. Unlike overallRmseDb, noise below the threshold still counts (a little)
    float totalNoiseToMaskDb = 0.0f;
    // Fraction of frames (and channels) where some band's noise is more than 1.5 dB over its mask
    // (PEAQ's RelDistFrames): how often coding noise is audible at all, however loud
    float distortedFrameFraction = 0.0f;
    // Average audible bandwidth, in Hz, of the source and the encoded audio (after PEAQ's
    // BandwidthRef and BandwidthTest), over frames where the source reaches past 8 kHz. A band
    // counts as reached when its level is 10 dB (source) or 5 dB (encoded) above the absolute
    // threshold of hearing; the encoded bandwidth is searched for below the source's
    float referenceBandwidthHz = 0.0f;
    float bandwidthHz = 0.0f;

    // Flutter: how much the encoded audio's level, relative to the source's, jumps between
    // successive 11.6 ms moments, in dB, averaged over audible 172 Hz bands (see measureFlutter).
    // The per-frame error can't see this, but level that wobbles from moment to moment is heard
    // as flutter even when each moment's error is masked. 0 means the level tracks the source
    struct FlutterRegion {
      float lowHz = 0.0f;
      float highHz = 0.0f;
      float flutterDb = 0.0f;
    };
    float flutterDb = 0.0f;
    std::vector<FlutterRegion> flutterRegions;
  };

  // The frequency grid a comparison's psychoacoustic model must report thresholds on: the bins
  // of the analysis FFT
  Psychoacoustics::FrequencyGrid getComparisonFrequencyGrid(uint32_t sampleRate, const PerceptualComparisonOptions& options);

  // Create a psychoacoustic model suited to a comparison (on its frequency grid)
  // @param type Which model to create
  // @param calibration Converts the audio's sample values to physical loudness
  // @param sampleRate Sample rate of the audio to compare
  // @param options The comparison's options
  // @param maskingOptions Settings for the dynamic masking model (null for the defaults)
  std::unique_ptr<Psychoacoustics::IPsychoacousticModel> createComparisonModel(
    Psychoacoustics::PsychoacousticModelType type,
    const Psychoacoustics::LoudnessCalibration& calibration,
    uint32_t sampleRate,
    const PerceptualComparisonOptions& options,
    const Psychoacoustics::DynamicMaskingModelOptions* maskingOptions = nullptr);

  // Compare a lossless target WAV file against a lossy encoded WAV file, computing the
  // FFT-based perceptual error (in decibels, above the model's perceptual thresholds) for
  // successive overlapped analysis frames.
  //
  // Both files must be uncompressed PCM with the same sample rate and channel count. If the
  // two files have different lengths, a warning is logged and the shorter length is used.
  //
  // @param targetFilename Lossless (reference) WAV file
  // @param encodedFilename Lossy (encoded) WAV file to evaluate against the target
  // @param options Analysis frame size / overlap settings
  // @param modelType Which psychoacoustic model supplies the thresholds
  // @param calibration Converts the files' sample values to physical loudness
  // @param result Populated with per-frame and overall perceptual error results
  // @return true on success, false if the files couldn't be read or are incompatible
  bool perceptuallyCompareWavFiles(
    const std::string& losslessSourceFilename,
    const std::string& lossyEncodedFilename,
    const PerceptualComparisonOptions& options,
    Psychoacoustics::PsychoacousticModelType modelType,
    const Psychoacoustics::LoudnessCalibration& calibration,
    PerceptualComparisonResult& result);

  // Compare lossless source audio against lossy encoded audio already in memory. This is the
  // core of perceptuallyCompareWavFiles, usable without writing either signal to disk.
  // The thresholds come from the model, which analyzes the source audio (the signal that does
  // the masking), and the model's calibration converts all amplitudes to dB SPL.
  // @param sourceChannels Lossless (reference) samples per channel (1 or 2 channels), in the
  //   model calibration's amplitude units (+/-32768 for readWavFile's signed 16-bit range)
  // @param encodedChannels Lossy (encoded) samples per channel, same range and channel count
  // @param sampleRate Sample rate in Hz shared by both signals
  // @param options Analysis frame size / overlap settings
  // @param model A model that hasn't been given any input yet, with this sample rate and the
  //   comparison's frequency grid (see createComparisonModel)
  // @param result Populated with per-frame and overall perceptual error results
  // @return true on success, false if the options or inputs are invalid or incompatible
  bool perceptuallyCompareAudio(
    const std::vector<FloatArray>& sourceChannels,
    const std::vector<FloatArray>& encodedChannels,
    uint32_t sampleRate,
    const PerceptualComparisonOptions& options,
    Psychoacoustics::IPsychoacousticModel& model,
    PerceptualComparisonResult& result);

  // Find the delay of the encoded audio relative to the source, by cross-correlating a stretch
  // of the channels' sum (about 3 seconds from a third of the way in)
  // @param maxDelaySamples Largest delay, either way, to search
  // @param outDelaySamples Encoded sample i + delay lines up with source sample i
  // @param outIsInverted Whether the encoded audio is polarity inverted
  // @return false if the audio is too short or silent to align
  bool findEncodedDelay(
    const std::vector<FloatArray>& sourceChannels,
    const std::vector<FloatArray>& encodedChannels,
    int maxDelaySamples,
    int& outDelaySamples,
    bool& outIsInverted);

  // Measure flutter (see PerceptualComparisonResult::flutterDb): with 2048-sample Hann windows
  // every 512 samples, find each 172 Hz band's encoded level minus source level in dB, and average
  // how much that changes between successive windows. Only bands within 45 dB of the window's
  // loudest band and above 20 dB SPL count, so inaudible bands don't add noise to the measure.
  // @param sourceStart, encodedStart Sample offsets that line the two signals up
  // @param numSamples Number of aligned samples to measure
  // @param calibration Converts amplitudes to dB SPL
  // @param result Its flutterDb and flutterRegions are set
  void measureFlutter(
    const std::vector<FloatArray>& sourceChannels, size_t sourceStart,
    const std::vector<FloatArray>& encodedChannels, size_t encodedStart,
    size_t numSamples, uint32_t sampleRate,
    const Psychoacoustics::LoudnessCalibration& calibration,
    PerceptualComparisonResult& result);

  // Summary statistics of a comparison's per-frame errors
  struct ComparisonSummary {
    // RMS of all frames' errors, which weights bad frames more than a plain average
    float overallRmseDb = 0.0f;
    float medianDb = 0.0f;
    float percentile95Db = 0.0f;
    float worstDb = 0.0f;
    // The worst frame, and the time it starts
    int worstFrameIndex = 0;
    double worstFrameSeconds = 0.0;
  };
  ComparisonSummary summarizeComparison(const PerceptualComparisonResult& result);

  // Log a short summary of a comparison: the overall score, plus the median, 95th percentile
  // and worst analysis frames (with time), so problem areas are easy to find.
  void logComparisonSummary(const PerceptualComparisonResult& result, const char* logCategory);

  // Write a comparison result out as JSON, for inspection with an external tool (e.g.
  // tools/wav_compare_viewer.html). Requires the result to have been computed with
  // PerceptualComparisonOptions::storePerBinSpectrums = true, otherwise the per-frame
  // spectrum/error arrays will be written out empty.
  // @return true on success, false if the file couldn't be written
  bool writeComparisonResultJson(const PerceptualComparisonResult& result, const std::string& filename);

  // Write a compact JSON summary of a comparison, for scripts: the summary statistics, settings,
  // and every frame's error (but no per-bin data)
  // @return true on success, false if the file couldn't be written
  bool writeComparisonSummaryJson(const PerceptualComparisonResult& result, const std::string& filename);
}
