#include <gtest/gtest.h>

#include <vector>

#include "RateConverter.h"

namespace {

std::vector<int16_t> convert(const std::vector<int16_t>& input, const uint32_t inRate, const uint32_t outRate) {
  RateConverter converter;
  converter.begin(inRate, outRate);
  std::vector<int16_t> output;
  int16_t produced[RateConverter::MAX_OUTPUT_PER_INPUT];
  for (const int16_t sample : input) {
    const size_t count = converter.push(sample, produced);
    output.insert(output.end(), produced, produced + count);
  }
  return output;
}

}  // namespace

TEST(RateConverter, SameRatePassesSamplesThrough) {
  const std::vector<int16_t> input = {1, -2, 3, -4, 32767, -32768};
  EXPECT_EQ(convert(input, 16000, 16000), input);
}

TEST(RateConverter, HalvingAveragesPairs) {
  EXPECT_EQ(convert({10, 20, 30, 50, -8, -4}, 32000, 16000), (std::vector<int16_t>{15, 40, -6}));
}

TEST(RateConverter, DoublingRepeatsSamples) {
  EXPECT_EQ(convert({7, -9}, 8000, 16000), (std::vector<int16_t>{7, 7, -9, -9}));
}

TEST(RateConverter, OutputLengthMatchesTheRateRatio) {
  // One second of 44.1 kHz input is one second of 16 kHz output.
  EXPECT_EQ(convert(std::vector<int16_t>(44100, 100), 44100, 16000).size(), 16000u);
  EXPECT_EQ(convert(std::vector<int16_t>(48000, 100), 48000, 16000).size(), 16000u);
  EXPECT_EQ(convert(std::vector<int16_t>(22050, 100), 22050, 16000).size(), 16000u);
  EXPECT_EQ(convert(std::vector<int16_t>(11025, 100), 11025, 16000).size(), 16000u);
}

TEST(RateConverter, ConstantSignalKeepsItsLevel) {
  for (const int16_t sample : convert(std::vector<int16_t>(4410, -12345), 44100, 16000)) {
    EXPECT_EQ(sample, -12345);
  }
}

TEST(RateConverter, FullScaleInputDoesNotOverflow) {
  for (const int16_t sample : convert(std::vector<int16_t>(4800, 32767), 48000, 16000)) {
    EXPECT_EQ(sample, 32767);
  }
}
