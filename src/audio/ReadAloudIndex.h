#pragma once

// Timing index for prepared read-aloud audio. Pure logic with no hardware or
// storage dependency, so it is covered by the host tests in test/read_aloud_index.
//
// A chapter's index is a sorted list of cues, one per spoken sentence. Each cue
// ties a reading position to a point in that chapter's audio:
//   textOffset  zero-based visible codepoint offset in the chapter, the same
//               counter Section::getVisibleTextOffsetForPage() reports
//   sample      zero-based PCM frame where that sentence starts
// Positions between two cues are interpolated linearly.

#include <cstddef>
#include <cstdint>

namespace readaloud {

struct Cue {
  uint32_t textOffset;
  uint32_t sample;
};

// On-disk header of a chapter index (.idx), little-endian, followed by
// cueCount Cue records.
struct IndexHeader {
  char magic[4];  // "RAIX"
  uint16_t version;
  uint16_t reserved;
  uint32_t sampleRate;
  uint32_t totalSamples;
  uint32_t totalTextLength;
  uint32_t cueCount;
};
static_assert(sizeof(IndexHeader) == 24, "index header layout is part of the file format");
static_assert(sizeof(Cue) == 8, "cue layout is part of the file format");

inline constexpr uint16_t INDEX_VERSION = 1;
inline constexpr uint32_t SAMPLE_RATE = 16000;
// A page that starts this close before a sentence begins with that sentence
// rather than replaying the previous one.
inline constexpr uint32_t START_SLACK_CODEPOINTS = 8;

// Index of the last cue starting at or before textOffset; 0 when none does.
inline size_t cueAtOrBefore(const Cue* cues, const size_t count, const uint32_t textOffset) {
  size_t lo = 0;
  size_t hi = count;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (cues[mid].textOffset <= textOffset) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo == 0 ? 0 : lo - 1;
}

// The cue playback starts from for a page beginning at textOffset. Returns
// count when the page lies beyond the audio.
inline size_t startCueFor(const Cue* cues, const size_t count, const uint32_t textOffset,
                          const uint32_t totalTextLength) {
  if (count == 0 || textOffset >= totalTextLength) return count;
  const size_t at = cueAtOrBefore(cues, count, textOffset);
  if (cues[at].textOffset >= textOffset) return at;
  const size_t next = at + 1;
  if (next < count && cues[next].textOffset - textOffset <= START_SLACK_CODEPOINTS) return next;
  return at;
}

// Reading position being spoken at the given audio frame.
inline uint32_t textOffsetForSample(const Cue* cues, const size_t count, const uint32_t sample,
                                    const uint32_t totalSamples, const uint32_t totalTextLength) {
  if (count == 0) return 0;
  if (sample >= totalSamples) return totalTextLength;
  size_t lo = 0;
  size_t hi = count;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (cues[mid].sample <= sample) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  if (lo == 0) return cues[0].textOffset;
  const Cue& from = cues[lo - 1];
  const uint32_t toText = lo < count ? cues[lo].textOffset : totalTextLength;
  const uint32_t toSample = lo < count ? cues[lo].sample : totalSamples;
  if (toSample <= from.sample || toText <= from.textOffset) return from.textOffset;
  const uint64_t span = static_cast<uint64_t>(toText - from.textOffset) * (sample - from.sample);
  return from.textOffset + static_cast<uint32_t>(span / (toSample - from.sample));
}

}  // namespace readaloud
