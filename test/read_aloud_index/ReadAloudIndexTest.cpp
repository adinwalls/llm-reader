#include <gtest/gtest.h>

#include "ReadAloudIndex.h"

using readaloud::Cue;

namespace {

// Three sentences: text 0-99 in the first second, 100-299 in the next two,
// 300-399 in the last; 400 codepoints and 4 s (64000 frames) in all.
constexpr Cue CUES[] = {{0, 0}, {100, 16000}, {300, 48000}};
constexpr size_t COUNT = 3;
constexpr uint32_t TOTAL_SAMPLES = 64000;
constexpr uint32_t TOTAL_TEXT = 400;

}  // namespace

TEST(ReadAloudIndex, StartsAtTheSentenceContainingThePage) {
  EXPECT_EQ(readaloud::startCueFor(CUES, COUNT, 0, TOTAL_TEXT), 0u);
  EXPECT_EQ(readaloud::startCueFor(CUES, COUNT, 100, TOTAL_TEXT), 1u);
  EXPECT_EQ(readaloud::startCueFor(CUES, COUNT, 200, TOTAL_TEXT), 1u);
  EXPECT_EQ(readaloud::startCueFor(CUES, COUNT, 399, TOTAL_TEXT), 2u);
}

TEST(ReadAloudIndex, PageJustBeforeASentenceStartsWithThatSentence) {
  // A page whose first codepoints are whitespace ahead of the next sentence
  // must not replay the sentence before it.
  EXPECT_EQ(readaloud::startCueFor(CUES, COUNT, 100 - readaloud::START_SLACK_CODEPOINTS, TOTAL_TEXT), 1u);
  EXPECT_EQ(readaloud::startCueFor(CUES, COUNT, 100 - readaloud::START_SLACK_CODEPOINTS - 1, TOTAL_TEXT), 0u);
}

TEST(ReadAloudIndex, PageBeyondTheAudioHasNoStart) {
  EXPECT_EQ(readaloud::startCueFor(CUES, COUNT, TOTAL_TEXT, TOTAL_TEXT), COUNT);
  EXPECT_EQ(readaloud::startCueFor(CUES, 0, 0, TOTAL_TEXT), 0u);
}

TEST(ReadAloudIndex, TextBeforeTheFirstSentenceStartsWithIt) {
  constexpr Cue lateStart[] = {{50, 0}, {100, 16000}};
  EXPECT_EQ(readaloud::startCueFor(lateStart, 2, 0, TOTAL_TEXT), 0u);
}

TEST(ReadAloudIndex, PositionIsInterpolatedWithinASentence) {
  EXPECT_EQ(readaloud::textOffsetForSample(CUES, COUNT, 0, TOTAL_SAMPLES, TOTAL_TEXT), 0u);
  EXPECT_EQ(readaloud::textOffsetForSample(CUES, COUNT, 8000, TOTAL_SAMPLES, TOTAL_TEXT), 50u);
  EXPECT_EQ(readaloud::textOffsetForSample(CUES, COUNT, 16000, TOTAL_SAMPLES, TOTAL_TEXT), 100u);
  EXPECT_EQ(readaloud::textOffsetForSample(CUES, COUNT, 32000, TOTAL_SAMPLES, TOTAL_TEXT), 200u);
  // The last sentence runs to the end of the chapter text.
  EXPECT_EQ(readaloud::textOffsetForSample(CUES, COUNT, 56000, TOTAL_SAMPLES, TOTAL_TEXT), 350u);
}

TEST(ReadAloudIndex, FinishedAudioReportsTheEndOfTheChapter) {
  EXPECT_EQ(readaloud::textOffsetForSample(CUES, COUNT, TOTAL_SAMPLES, TOTAL_SAMPLES, TOTAL_TEXT), TOTAL_TEXT);
  EXPECT_EQ(readaloud::textOffsetForSample(CUES, COUNT, TOTAL_SAMPLES + 5, TOTAL_SAMPLES, TOTAL_TEXT), TOTAL_TEXT);
}

TEST(ReadAloudIndex, PositionNeverMovesBackwards) {
  uint32_t previous = 0;
  for (uint32_t sample = 0; sample <= TOTAL_SAMPLES; sample += 500) {
    const uint32_t offset = readaloud::textOffsetForSample(CUES, COUNT, sample, TOTAL_SAMPLES, TOTAL_TEXT);
    EXPECT_GE(offset, previous);
    previous = offset;
  }
}
