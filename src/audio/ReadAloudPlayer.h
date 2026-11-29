#pragma once

// Plays prepared read-aloud audio for a book and reports the reading position
// being spoken, so the reader can keep the page in step with the voice.
//
// Audio is prepared off-device (tools/readaloud) and stored on the SD card:
//
//   /readaloud/<book file name>/
//       0007.wav   chapter audio for spine item 7: 16 kHz, mono, 16-bit PCM
//       0007.idx   timing index (see ReadAloudIndex.h)
//
// Builds without CROSSPOINT_READ_ALOUD compile the stub bodies, so callers need
// no conditionals: supported() is false and every start() fails.

#include <cstdint>
#include <string>

namespace readaloud {

inline constexpr uint8_t DEFAULT_VOLUME = 60;
inline constexpr uint8_t VOLUME_STEP = 10;

// True when this build and board can play audio.
bool supported();

// True when the SD card holds prepared audio for the book.
bool bookHasAudio(const std::string& bookPath);

// Starts speaking the chapter from the sentence at textOffset, replacing any
// playback in progress. Returns false when the chapter has no audio at or after
// that position, or playback could not start.
bool start(const std::string& bookPath, int spineIndex, uint32_t textOffset);

// Stops playback but keeps the audio hardware ready for the next start().
void stop();

// Stops playback and powers the audio hardware down.
void shutdown();

// True while audio is being produced.
bool playing();

// Reading position (visible codepoint offset in the chapter) being spoken now.
uint32_t textOffset();

// Output volume, 0-100.
void setVolume(uint8_t percent);

}  // namespace readaloud
