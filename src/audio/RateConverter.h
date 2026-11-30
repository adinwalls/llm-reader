#pragma once

// Converts mono 16-bit audio from a file's sample rate to the output rate.
// Pure integer logic, covered by test/rate_converter.
//
// Going down in rate, each output sample is the average of the input samples
// it spans; going up, input samples repeat. The averaging is a plain box
// filter: enough for speech-band output, not a high-quality resampler.

#include <cstddef>
#include <cstdint>

class RateConverter {
 public:
  // One input sample yields at most this many output samples (inRate >= outRate / 4).
  static constexpr size_t MAX_OUTPUT_PER_INPUT = 4;

  void begin(const uint32_t inputRate, const uint32_t outputRate) {
    inRate = inputRate;
    outRate = outputRate;
    phase = 0;
    sum = 0;
    count = 0;
  }

  // Feeds one input sample; writes 0..MAX_OUTPUT_PER_INPUT samples to out and
  // returns how many.
  size_t push(const int16_t sample, int16_t* out) {
    sum += sample;
    ++count;
    phase += outRate;
    size_t produced = 0;
    while (phase >= inRate && produced < MAX_OUTPUT_PER_INPUT) {
      phase -= inRate;
      out[produced++] = static_cast<int16_t>(sum / count);
    }
    if (produced > 0) {
      sum = 0;
      count = 0;
    }
    return produced;
  }

 private:
  uint32_t inRate = 1;
  uint32_t outRate = 1;
  uint32_t phase = 0;
  int32_t sum = 0;
  int32_t count = 0;
};
