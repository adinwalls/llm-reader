#pragma once

// Barebones MP3 player: plays the files in /music on the SD card in name
// order, through HalAudio. Playback continues across activities, so music can
// run while a book is open. On boards without audio every call is inert.

#include <cstddef>
#include <cstdint>

namespace music {

inline constexpr size_t MAX_TRACKS = 100;
// Longer file names are left out of the list.
inline constexpr size_t MAX_NAME_BYTES = 96;
inline constexpr char MUSIC_DIR[] = "/music";

enum class State : uint8_t { Stopped, Playing, Paused };

// Reads the track list from MUSIC_DIR; returns the number of tracks. Keeps the
// list in one allocation until release().
size_t scan();
size_t trackCount();
const char* trackName(size_t index);

bool play(size_t index);
void togglePause();
// Next track, wrapping to the first after the last.
void next();
void stop();

State state();
// Index of the track playing or paused, -1 when stopped.
int currentTrack();

// Moves on when a track ends; call once per main loop pass.
void tick();
// Frees the track list when nothing is playing.
void release();

}  // namespace music
