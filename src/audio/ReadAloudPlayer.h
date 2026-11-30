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
// Output goes through HalAudio, to the speaker or a Bluetooth device. On
// boards without audio supported() is false and every start() fails.

#include <HalAudio.h>

#include <cstdint>
#include <string>

namespace readaloud {

// True when this build can play audio. A constant, so code behind it is
// dropped from builds for boards without audio.
inline constexpr bool supported() { return HalAudio::SUPPORTED; }

// True when the SD card holds prepared audio for the book.
bool bookHasAudio(const std::string& bookPath);

// Starts speaking the chapter from the sentence at textOffset, replacing any
// playback in progress. Returns false when the chapter has no audio at or after
// that position, or playback could not start.
bool start(const std::string& bookPath, int spineIndex, uint32_t textOffset);

// Stops playback. The audio hardware stays up; see HalAudio::powerDown().
void stop();

// True while audio is being produced.
bool playing();

// True from a successful start() until stop(), including after the chapter's
// audio has run out. False once something else has taken the output or
// changed where it goes.
bool active();

// Reading position (visible codepoint offset in the chapter) being spoken now.
uint32_t textOffset();

}  // namespace readaloud
