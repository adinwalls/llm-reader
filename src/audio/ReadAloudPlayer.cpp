#include "ReadAloudPlayer.h"

#if FREEINK_DEVICE_METALIO_EINK4

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>

#include "ReadAloudIndex.h"

namespace readaloud {

namespace {

constexpr const char* TAG = "ALOUD";
constexpr const char* AUDIO_ROOT = "/readaloud/";
constexpr uint32_t BYTES_PER_SAMPLE = 2;  // mono, 16-bit
// 16384 sentences is far beyond any single chapter; the cap bounds the allocation.
constexpr uint32_t MAX_CUES = 16384;

struct Session {
  HalFile file;
  // One allocation per chapter, 8 bytes per sentence, freed when it closes.
  std::unique_ptr<Cue[]> cues;
  uint32_t cueCount = 0;
  uint32_t totalSamples = 0;
  uint32_t totalTextLength = 0;
  uint32_t startSample = 0;
  uint32_t samplesToPlay = 0;
  // Written by the audio task, read by the main loop.
  std::atomic<uint32_t> samplesPlayed{0};
  bool active = false;
};

Session& session() {
  static Session instance;
  return instance;
}

uint32_t getLE32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t getLE16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

std::string audioDir(const std::string& bookPath) {
  const size_t slash = bookPath.find_last_of('/');
  return std::string(AUDIO_ROOT) + (slash == std::string::npos ? bookPath : bookPath.substr(slash + 1));
}

std::string chapterPath(const std::string& bookPath, const int spineIndex, const char* extension) {
  char name[16];
  snprintf(name, sizeof(name), "/%04d.%s", spineIndex, extension);
  return audioDir(bookPath) + name;
}

bool loadIndex(Session& s, const std::string& path) {
  HalFile idx;
  if (!Storage.openFileForRead(TAG, path, idx)) return false;
  IndexHeader header;
  bool ok = idx.read(&header, sizeof(header)) == static_cast<int>(sizeof(header)) &&
            memcmp(header.magic, "RAIX", 4) == 0 && header.version == INDEX_VERSION &&
            header.sampleRate == HalAudio::SAMPLE_RATE && header.cueCount > 0 && header.cueCount <= MAX_CUES;
  if (ok) {
    s.cues = makeUniqueNoThrow<Cue[]>(header.cueCount);
    const int bytes = static_cast<int>(header.cueCount * sizeof(Cue));
    if (!s.cues) LOG_ERR(TAG, "No memory for the timing index (%d bytes)", bytes);
    ok = s.cues && idx.read(s.cues.get(), bytes) == bytes;
  }
  if (!ok) {
    LOG_ERR(TAG, "Unusable index: %s", path.c_str());
    s.cues.reset();
    return false;
  }
  s.cueCount = header.cueCount;
  s.totalSamples = header.totalSamples;
  s.totalTextLength = header.totalTextLength;
  return true;
}

// Finds the PCM data in the chapter WAV and checks it is mono 16-bit at the
// output rate.
bool locateWavData(HalFile& file, size_t& dataStart, uint32_t& dataLength) {
  uint8_t riff[12];
  if (!file.seek(0) || file.read(riff, sizeof(riff)) != static_cast<int>(sizeof(riff))) return false;
  if (memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) return false;
  size_t pos = sizeof(riff);
  bool formatOk = false;
  for (int guard = 0; guard < 32; ++guard) {
    uint8_t chunk[8];
    if (!file.seek(pos) || file.read(chunk, sizeof(chunk)) != static_cast<int>(sizeof(chunk))) return false;
    const uint32_t size = getLE32(chunk + 4);
    pos += sizeof(chunk);
    if (memcmp(chunk, "fmt ", 4) == 0) {
      uint8_t fmt[16];
      if (size < sizeof(fmt) || file.read(fmt, sizeof(fmt)) != static_cast<int>(sizeof(fmt))) return false;
      formatOk = getLE16(fmt) == 1 && getLE16(fmt + 2) == 1 && getLE32(fmt + 4) == HalAudio::SAMPLE_RATE &&
                 getLE16(fmt + 14) == 16;
    } else if (memcmp(chunk, "data", 4) == 0) {
      dataStart = pos;
      dataLength = size;
      return formatOk;
    }
    pos += size + (size & 1);
  }
  return false;
}

// Audio task: hands the next samples of the chapter to the output. The main
// loop only touches the session's file once the output is no longer ours.
size_t readSamples(void* context, int16_t* samples, const size_t maxSamples) {
  Session& s = *static_cast<Session*>(context);
  const uint32_t played = s.samplesPlayed.load();
  const size_t wanted = std::min<size_t>(maxSamples, s.samplesToPlay - played);
  if (wanted == 0) return 0;
  // ESP32 is little-endian, as the file's samples are.
  const int bytes = s.file.read(samples, wanted * BYTES_PER_SAMPLE);
  if (bytes <= 0) return 0;
  const size_t count = static_cast<size_t>(bytes) / BYTES_PER_SAMPLE;
  s.samplesPlayed.store(played + static_cast<uint32_t>(count));
  return count;
}

void closeSession(Session& s) {
  Audio.stop(&s);
  if (s.file) s.file.close();
  s.cues.reset();
  s.cueCount = 0;
  s.active = false;
}

}  // namespace

bool bookHasAudio(const std::string& bookPath) { return Storage.exists(audioDir(bookPath).c_str()); }

bool start(const std::string& bookPath, const int spineIndex, const uint32_t textOffset) {
  Session& s = session();
  closeSession(s);

  if (!loadIndex(s, chapterPath(bookPath, spineIndex, "idx"))) return false;
  const size_t cue = startCueFor(s.cues.get(), s.cueCount, textOffset, s.totalTextLength);
  if (cue >= s.cueCount) {
    closeSession(s);
    return false;
  }

  size_t wavData = 0;
  uint32_t wavBytes = 0;
  const std::string wavPath = chapterPath(bookPath, spineIndex, "wav");
  if (!Storage.openFileForRead(TAG, wavPath, s.file) || !locateWavData(s.file, wavData, wavBytes)) {
    LOG_ERR(TAG, "Unusable audio: %s", wavPath.c_str());
    closeSession(s);
    return false;
  }
  s.totalSamples = std::min(s.totalSamples, wavBytes / BYTES_PER_SAMPLE);
  s.startSample = s.cues[cue].sample;
  if (s.startSample >= s.totalSamples ||
      !s.file.seek(wavData + static_cast<size_t>(s.startSample) * BYTES_PER_SAMPLE)) {
    closeSession(s);
    return false;
  }
  s.samplesToPlay = s.totalSamples - s.startSample;
  s.samplesPlayed.store(0);

  s.active = true;
  if (!Audio.play(readSamples, &s)) {
    LOG_ERR(TAG, "Playback did not start for spine %d", spineIndex);
    closeSession(s);
    return false;
  }
  LOG_INF(TAG, "Speaking spine %d from sample %u", spineIndex, static_cast<unsigned>(s.startSample));
  return true;
}

void stop() { closeSession(session()); }

bool playing() {
  const Session& s = session();
  return s.active && Audio.playing(&s);
}

bool active() {
  const Session& s = session();
  return s.active && Audio.owns(&s);
}

uint32_t textOffset() {
  const Session& s = session();
  if (!s.active || !s.cues) return 0;
  return textOffsetForSample(s.cues.get(), s.cueCount, s.startSample + s.samplesPlayed.load(), s.totalSamples,
                             s.totalTextLength);
}

}  // namespace readaloud

#else  // FREEINK_DEVICE_METALIO_EINK4

namespace readaloud {
bool bookHasAudio(const std::string&) { return false; }
bool start(const std::string&, int, uint32_t) { return false; }
void stop() {}
bool playing() { return false; }
bool active() { return false; }
uint32_t textOffset() { return 0; }
}  // namespace readaloud

#endif  // FREEINK_DEVICE_METALIO_EINK4
