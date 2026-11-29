#include "ReadAloudPlayer.h"

#if CROSSPOINT_READ_ALOUD

#include <AudioManager.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "ReadAloudIndex.h"

namespace readaloud {

namespace {

constexpr const char* TAG = "ALOUD";
constexpr const char* AUDIO_ROOT = "/readaloud/";
constexpr size_t WAV_HEADER_BYTES = 44;
constexpr uint32_t BYTES_PER_SAMPLE = 2;  // mono, 16-bit
// 16384 sentences is far beyond any single chapter; the cap bounds the allocation.
constexpr uint32_t MAX_CUES = 16384;

struct Session {
  AudioManager audio;
  HalFile file;
  std::unique_ptr<Cue[]> cues;
  uint32_t cueCount = 0;
  uint32_t totalSamples = 0;
  uint32_t totalTextLength = 0;
  // The driver is handed a WAV that begins at the chosen sentence: this header,
  // followed by the file's PCM data from dataBase onwards.
  uint8_t header[WAV_HEADER_BYTES] = {};
  size_t dataBase = 0;
  uint32_t dataBytes = 0;
  uint32_t startSample = 0;
  size_t virtualPos = 0;
  std::atomic<uint32_t> bytesPlayed{0};
  bool active = false;
  uint8_t volume = DEFAULT_VOLUME;
};

Session& session() {
  static Session instance;
  return instance;
}

void putLE16(uint8_t* p, const uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}

void putLE32(uint8_t* p, const uint32_t v) {
  putLE16(p, static_cast<uint16_t>(v));
  putLE16(p + 2, static_cast<uint16_t>(v >> 16));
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
            header.sampleRate == SAMPLE_RATE && header.cueCount > 0 && header.cueCount <= MAX_CUES;
  if (ok) {
    s.cues.reset(new (std::nothrow) Cue[header.cueCount]);
    const int bytes = static_cast<int>(header.cueCount * sizeof(Cue));
    ok = s.cues && idx.read(s.cues.get(), bytes) == bytes;
  }
  idx.close();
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

// Finds the PCM data in the chapter WAV and checks it is 16 kHz mono 16-bit.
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
      formatOk = getLE16(fmt) == 1 && getLE16(fmt + 2) == 1 && getLE32(fmt + 4) == SAMPLE_RATE &&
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

void buildHeader(uint8_t* h, const uint32_t dataBytes) {
  memcpy(h, "RIFF", 4);
  putLE32(h + 4, 36 + dataBytes);
  memcpy(h + 8, "WAVEfmt ", 8);
  putLE32(h + 16, 16);
  putLE16(h + 20, 1);  // PCM
  putLE16(h + 22, 1);  // mono
  putLE32(h + 24, SAMPLE_RATE);
  putLE32(h + 28, SAMPLE_RATE * BYTES_PER_SAMPLE);
  putLE16(h + 32, BYTES_PER_SAMPLE);
  putLE16(h + 34, 16);
  memcpy(h + 36, "data", 4);
  putLE32(h + 40, dataBytes);
}

// Driver callbacks. They run on the audio task while playback is active; the
// control functions below only touch the session after audio.stop() returned.
bool sourceSeek(const size_t pos) {
  Session& s = session();
  if (pos > WAV_HEADER_BYTES + s.dataBytes) return false;
  s.virtualPos = pos;
  if (pos < WAV_HEADER_BYTES) return true;
  return s.file.seek(s.dataBase + (pos - WAV_HEADER_BYTES));
}

int sourceRead(uint8_t* dst, const size_t len) {
  Session& s = session();
  if (s.virtualPos < WAV_HEADER_BYTES) {
    const size_t n = std::min(len, WAV_HEADER_BYTES - s.virtualPos);
    memcpy(dst, s.header + s.virtualPos, n);
    s.virtualPos += n;
    if (s.virtualPos == WAV_HEADER_BYTES && !s.file.seek(s.dataBase)) return -1;
    return static_cast<int>(n);
  }
  const size_t consumed = s.virtualPos - WAV_HEADER_BYTES;
  const size_t n = std::min(len, static_cast<size_t>(s.dataBytes) - consumed);
  if (n == 0) return 0;
  const int got = s.file.read(dst, n);
  if (got <= 0) return got;
  s.virtualPos += static_cast<size_t>(got);
  s.bytesPlayed.store(static_cast<uint32_t>(s.virtualPos - WAV_HEADER_BYTES));
  return got;
}

void closeSession(Session& s) {
  s.audio.stop();
  if (s.file) s.file.close();
  s.cues.reset();
  s.cueCount = 0;
  s.active = false;
}

}  // namespace

bool supported() { return session().audio.present(); }

bool bookHasAudio(const std::string& bookPath) { return supported() && Storage.exists(audioDir(bookPath).c_str()); }

bool start(const std::string& bookPath, const int spineIndex, const uint32_t textOffset) {
  Session& s = session();
  if (!supported()) return false;
  closeSession(s);

  if (!loadIndex(s, chapterPath(bookPath, spineIndex, "idx"))) return false;
  const size_t cue = startCueFor(s.cues.get(), s.cueCount, textOffset, s.totalTextLength);
  if (cue >= s.cueCount || s.cues[cue].sample >= s.totalSamples) {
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
  const uint32_t wavSamples = wavBytes / BYTES_PER_SAMPLE;
  s.totalSamples = std::min(s.totalSamples, wavSamples);
  s.startSample = s.cues[cue].sample;
  if (s.startSample >= s.totalSamples) {
    closeSession(s);
    return false;
  }
  s.dataBase = wavData + static_cast<size_t>(s.startSample) * BYTES_PER_SAMPLE;
  s.dataBytes = (s.totalSamples - s.startSample) * BYTES_PER_SAMPLE;
  buildHeader(s.header, s.dataBytes);
  s.virtualPos = 0;
  s.bytesPlayed.store(0);

  s.audio.setVolume(s.volume);
  if (!s.audio.play({sourceRead, sourceSeek}, false)) {
    LOG_ERR(TAG, "Playback did not start for spine %d", spineIndex);
    closeSession(s);
    return false;
  }
  s.active = true;
  LOG_INF(TAG, "Speaking spine %d from sample %u", spineIndex, static_cast<unsigned>(s.startSample));
  return true;
}

void stop() { closeSession(session()); }

void shutdown() {
  Session& s = session();
  closeSession(s);
  s.audio.powerDown();
}

bool playing() {
  Session& s = session();
  return s.active && s.audio.isPlaying();
}

uint32_t textOffset() {
  Session& s = session();
  if (!s.active || !s.cues) return 0;
  const uint32_t sample = s.startSample + s.bytesPlayed.load() / BYTES_PER_SAMPLE;
  return textOffsetForSample(s.cues.get(), s.cueCount, sample, s.totalSamples, s.totalTextLength);
}

void setVolume(const uint8_t percent) {
  Session& s = session();
  s.volume = percent > 100 ? 100 : percent;
  s.audio.setVolume(s.volume);
}

}  // namespace readaloud

#else  // CROSSPOINT_READ_ALOUD

namespace readaloud {
bool supported() { return false; }
bool bookHasAudio(const std::string&) { return false; }
bool start(const std::string&, int, uint32_t) { return false; }
void stop() {}
void shutdown() {}
bool playing() { return false; }
uint32_t textOffset() { return 0; }
void setVolume(uint8_t) {}
}  // namespace readaloud

#endif  // CROSSPOINT_READ_ALOUD
