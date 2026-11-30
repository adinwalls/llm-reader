#include "MusicPlayer.h"

#include <HalAudio.h>

#if FREEINK_DEVICE_METALIO_EINK4

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <strings.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "AudioControl.h"
#include "RateConverter.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include <minimp3.h>

namespace music {

namespace {

constexpr const char* TAG = "MUSIC";
// Holds several of the largest MP3 frames (1441 bytes), so a decode call
// always sees a whole frame and the header after it.
constexpr size_t INPUT_BYTES = 8192;
constexpr size_t REFILL_BELOW_BYTES = 2048;
// Bytes one source call may pass over without finding a frame. A file with no
// MP3 data is then walked in slices of silence, so a stop is never kept
// waiting for the whole file.
constexpr size_t MAX_SKIP_BYTES = 64 * 1024;

// Everything one playback needs, about 20 KB in a single allocation that is
// reused from track to track and freed by stop().
struct Decoder {
  HalFile file;
  mp3dec_t mp3;
  uint8_t input[INPUT_BYTES];
  size_t inputLength = 0;
  size_t inputPos = 0;
  bool fileEnded = false;
  mp3d_sample_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
  size_t pcmFrames = 0;
  size_t pcmPos = 0;
  int channels = 1;
  uint32_t rate = 0;
  RateConverter converter;
  int16_t pending[RateConverter::MAX_OUTPUT_PER_INPUT];
  size_t pendingCount = 0;
  size_t pendingPos = 0;
};

// Identifies the music player to HalAudio; the decoder itself is reallocated.
char outputOwner;

std::unique_ptr<Decoder> decoder;
std::unique_ptr<char[]> names;  // MAX_TRACKS records of MAX_NAME_BYTES
size_t count = 0;
int current = -1;
State playState = State::Stopped;
// Read by the audio task.
std::atomic<bool> paused{false};

char* nameAt(const size_t index) { return names.get() + index * MAX_NAME_BYTES; }

bool isMp3(const char* name) {
  const size_t length = strlen(name);
  return length > 4 && name[0] != '.' && strcasecmp(name + length - 4, ".mp3") == 0;
}

int compareNames(const void* a, const void* b) {
  return strcasecmp(static_cast<const char*>(a), static_cast<const char*>(b));
}

void refill(Decoder& d) {
  const size_t remaining = d.inputLength - d.inputPos;
  memmove(d.input, d.input + d.inputPos, remaining);
  d.inputPos = 0;
  d.inputLength = remaining;
  const int got = d.file.read(d.input + remaining, INPUT_BYTES - remaining);
  if (got <= 0) {
    d.fileEnded = true;
    return;
  }
  d.inputLength += static_cast<size_t>(got);
}

enum class Decode : uint8_t { Frame, Searching, End };

// Decodes the next frame into d.pcm. Returns Searching when MAX_SKIP_BYTES
// went by without one, so the caller can return and be asked again.
Decode decodeFrame(Decoder& d) {
  size_t skipped = 0;
  for (;;) {
    if (d.inputLength - d.inputPos < REFILL_BELOW_BYTES && !d.fileEnded) refill(d);
    const size_t available = d.inputLength - d.inputPos;
    if (available == 0) return Decode::End;
    mp3dec_frame_info_t info;
    const int samples = mp3dec_decode_frame(&d.mp3, d.input + d.inputPos, static_cast<int>(available), d.pcm, &info);
    d.inputPos += static_cast<size_t>(info.frame_bytes);
    if (samples > 0) {
      if (static_cast<uint32_t>(info.hz) != d.rate) {
        d.rate = static_cast<uint32_t>(info.hz);
        d.converter.begin(d.rate, HalAudio::SAMPLE_RATE);
      }
      d.channels = info.channels;
      d.pcmFrames = static_cast<size_t>(samples);
      d.pcmPos = 0;
      return Decode::Frame;
    }
    // No frame: either bytes were skipped (tags, damage) or more are needed.
    if (info.frame_bytes == 0 && d.fileEnded) return Decode::End;
    skipped += static_cast<size_t>(info.frame_bytes);
    if (skipped >= MAX_SKIP_BYTES) return Decode::Searching;
  }
}

// Audio task: decoded music as mono samples at the output rate.
size_t readSamples(void*, int16_t* samples, const size_t maxSamples) {
  if (paused.load()) {
    // Silence keeps the bus and a Bluetooth link running while paused.
    memset(samples, 0, maxSamples * sizeof(int16_t));
    return maxSamples;
  }
  Decoder& d = *decoder;
  size_t produced = 0;
  while (produced < maxSamples) {
    if (d.pendingPos < d.pendingCount) {
      samples[produced++] = d.pending[d.pendingPos++];
    } else if (d.pcmPos < d.pcmFrames) {
      const mp3d_sample_t* frame = d.pcm + d.pcmPos * static_cast<size_t>(d.channels);
      const int16_t mono =
          d.channels == 2 ? static_cast<int16_t>((static_cast<int32_t>(frame[0]) + frame[1]) / 2) : frame[0];
      ++d.pcmPos;
      d.pendingCount = d.converter.push(mono, d.pending);
      d.pendingPos = 0;
    } else {
      const Decode result = decodeFrame(d);
      if (result == Decode::End) break;
      if (result == Decode::Searching) {
        memset(samples + produced, 0, (maxSamples - produced) * sizeof(int16_t));
        return maxSamples;
      }
    }
  }
  return produced;
}

// Positions the file after a leading ID3v2 tag, which can hold megabytes of
// cover art the decoder would otherwise scan through.
bool skipId3(HalFile& file) {
  uint8_t header[10];
  if (file.read(header, sizeof(header)) != static_cast<int>(sizeof(header))) return file.seek(0);
  if (memcmp(header, "ID3", 3) != 0) return file.seek(0);
  const size_t size = (static_cast<size_t>(header[6] & 0x7f) << 21) | (static_cast<size_t>(header[7] & 0x7f) << 14) |
                      (static_cast<size_t>(header[8] & 0x7f) << 7) | static_cast<size_t>(header[9] & 0x7f);
  return file.seek(sizeof(header) + size);
}

void endPlayback() {
  Audio.stop(&outputOwner);
  decoder.reset();
  current = -1;
  playState = State::Stopped;
  paused = false;
}

}  // namespace

size_t scan() {
  if (!names) names = makeUniqueNoThrow<char[]>(MAX_TRACKS * MAX_NAME_BYTES);
  if (!names) {
    LOG_ERR(TAG, "No memory for the track list (%u bytes)", static_cast<unsigned>(MAX_TRACKS * MAX_NAME_BYTES));
    return 0;
  }
  // The playing track is found again by name after the list is rebuilt.
  char playing[MAX_NAME_BYTES] = "";
  if (current >= 0) strlcpy(playing, nameAt(static_cast<size_t>(current)), sizeof(playing));

  count = 0;
  auto dir = Storage.open(MUSIC_DIR);
  if (dir && dir.isDirectory()) {
    char name[MAX_NAME_BYTES + 8];
    for (auto file = dir.openNextFile(); file && count < MAX_TRACKS; file = dir.openNextFile()) {
      if (file.isDirectory()) continue;
      file.getName(name, sizeof(name));
      if (strlen(name) >= MAX_NAME_BYTES || !isMp3(name)) continue;
      strlcpy(nameAt(count++), name, MAX_NAME_BYTES);
    }
  }
  qsort(names.get(), count, MAX_NAME_BYTES, compareNames);

  if (current >= 0) {
    int found = -1;
    for (size_t i = 0; i < count; ++i) {
      if (strcmp(nameAt(i), playing) == 0) found = static_cast<int>(i);
    }
    if (found < 0) {
      endPlayback();
      audiocontrol::releaseIfIdle();
    } else {
      current = found;
    }
  }
  return count;
}

size_t trackCount() { return count; }

const char* trackName(const size_t index) { return index < count ? nameAt(index) : ""; }

bool play(const size_t index) {
  if (index >= count) return false;
  // Our own previous track, if any, must be off the audio task before the
  // decoder is reused.
  Audio.stop(&outputOwner);
  if (!decoder) decoder = makeUniqueNoThrow<Decoder>();
  if (!decoder) {
    LOG_ERR(TAG, "No memory for the decoder (%u bytes)", static_cast<unsigned>(sizeof(Decoder)));
    endPlayback();
    return false;
  }
  Decoder& d = *decoder;
  if (d.file) d.file.close();
  char path[sizeof(MUSIC_DIR) + 1 + MAX_NAME_BYTES];
  snprintf(path, sizeof(path), "%s/%s", MUSIC_DIR, nameAt(index));
  if (!Storage.openFileForRead(TAG, path, d.file) || !skipId3(d.file)) {
    endPlayback();
    return false;
  }
  mp3dec_init(&d.mp3);
  d.inputLength = d.inputPos = 0;
  d.fileEnded = false;
  d.pcmFrames = d.pcmPos = 0;
  d.pendingCount = d.pendingPos = 0;
  d.rate = 0;

  paused = false;
  audiocontrol::applySettings();
  if (!Audio.play(readSamples, &outputOwner)) {
    LOG_ERR(TAG, "Playback did not start: %s", path);
    endPlayback();
    return false;
  }
  current = static_cast<int>(index);
  playState = State::Playing;
  LOG_INF(TAG, "Playing %s", path);
  return true;
}

void togglePause() {
  if (playState == State::Stopped) return;
  playState = playState == State::Playing ? State::Paused : State::Playing;
  paused = playState == State::Paused;
}

void next() {
  if (count == 0) return;
  play(current < 0 ? 0 : (static_cast<size_t>(current) + 1) % count);
}

void stop() {
  if (playState == State::Stopped) return;
  endPlayback();
  audiocontrol::releaseIfIdle();
}

State state() { return playState; }

int currentTrack() { return current; }

void tick() {
  if (playState == State::Stopped) return;
  if (!Audio.owns(&outputOwner)) {
    // Read Aloud took the output, or the route changed.
    stop();
    return;
  }
  if (playState != State::Playing || Audio.playing(&outputOwner)) return;
  // The track ended; a track that stopped on an error is not followed.
  const size_t following = static_cast<size_t>(current) + 1;
  if (!decoder || !decoder->fileEnded || following >= count || !play(following)) stop();
}

void release() {
  if (playState != State::Stopped) return;
  names.reset();
  count = 0;
}

}  // namespace music

#else  // FREEINK_DEVICE_METALIO_EINK4

namespace music {
size_t scan() { return 0; }
size_t trackCount() { return 0; }
const char* trackName(size_t) { return ""; }
bool play(size_t) { return false; }
void togglePause() {}
void next() {}
void stop() {}
State state() { return State::Stopped; }
int currentTrack() { return -1; }
void tick() {}
void release() {}
}  // namespace music

#endif  // FREEINK_DEVICE_METALIO_EINK4
