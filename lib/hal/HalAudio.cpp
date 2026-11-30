#include "HalAudio.h"

HalAudio HalAudio::instance;

#if FREEINK_DEVICE_METALIO_EINK4

#include <Arduino.h>
#include <Logging.h>
#include <MetalioAudio.h>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace {

namespace metalio = freeink::metalio;

constexpr const char* TAG = "AUDIO";
// The module needs this pause between the direction and the mode command
// (vendor firmware; the SDK uses the same value for the speaker mode).
constexpr uint32_t MODE_SETTLE_MS = 700;
constexpr uint32_t SCAN_TIMEOUT_MS = 30000;
constexpr uint32_t CONNECT_TIMEOUT_MS = 30000;
constexpr uint32_t WRITE_TIMEOUT_MS = 100;
constexpr size_t CHUNK_SAMPLES = 256;
// The source runs on this task. The MP3 decoder is the deepest caller: its
// frame scratch is about 16 KB, on top of the storage read path and the
// 3 KB of sample buffers in the loop below.
constexpr uint32_t TASK_STACK_BYTES = 28 * 1024;
constexpr UBaseType_t TASK_PRIORITY = 10;  // as the SDK AudioManager task

struct State {
  HalAudio::Source source = nullptr;
  void* context = nullptr;
  TaskHandle_t task = nullptr;
  std::atomic<bool> playing{false};
  std::atomic<bool> stopRequested{false};
  std::atomic<uint8_t> volume{60};
  bool acquired = false;
  bool amplifierOn = false;
  HalAudio::Route wantedRoute = HalAudio::Route::Speaker;
  HalAudio::Route moduleRoute = HalAudio::Route::Speaker;
  HalAudio::Link link = HalAudio::Link::Idle;
  uint32_t linkDeadline = 0;
  bool scanning = false;
  uint32_t scanDeadline = 0;
  btaudio::Device devices[HalAudio::MAX_DEVICES] = {};
  size_t deviceCount = 0;
  char line[96] = {};
  size_t lineLength = 0;
};

State state;

bool sendCommand(const char* command) {
  auto& uart = metalio::audioBus().uart;
  const size_t length = strlen(command);
  if (uart.write(reinterpret_cast<const uint8_t*>(command), length) != length) return false;
  uart.flush();
  return true;
}

// acquireAudio() leaves the module in speaker mode; this moves it to the
// wanted route. Blocks for MODE_SETTLE_MS when the mode changes.
bool applyRoute() {
  if (state.moduleRoute == state.wantedRoute) return true;
  const bool bluetooth = state.wantedRoute == HalAudio::Route::Bluetooth;
  if (!sendCommand(bluetooth ? "AT+TX=1\r\n" : "AT+RX=2\r\n")) return false;
  delay(MODE_SETTLE_MS);
  if (!sendCommand(bluetooth ? "AT+MODE=2\r\n" : "AT+MODE=1\r\n")) return false;
  state.moduleRoute = state.wantedRoute;
  state.link = HalAudio::Link::Idle;
  state.scanning = false;
  LOG_INF(TAG, "Route: %s", bluetooth ? "bluetooth" : "speaker");
  return true;
}

bool ensureAcquired() {
  if (!state.acquired) {
    if (!metalio::acquireAudio(&state, false)) {
      LOG_ERR(TAG, "Audio module did not start");
      return false;
    }
    state.acquired = true;
    state.moduleRoute = HalAudio::Route::Speaker;
    state.lineLength = 0;
  }
  return applyRoute();
}

void setAmplifier(const bool on) {
  if (state.amplifierOn == on) return;
  metalio::setAmplifier(on);
  state.amplifierOn = on;
}

bool writeAll(i2s_chan_handle_t tx, const int32_t* slots, size_t bytes) {
  const auto* data = reinterpret_cast<const uint8_t*>(slots);
  while (bytes > 0 && !state.stopRequested) {
    size_t written = 0;
    // A missing module clock must time out, not trap stop().
    if (i2s_channel_write(tx, data, bytes, &written, WRITE_TIMEOUT_MS) != ESP_OK || written == 0 || written > bytes) {
      return false;
    }
    data += written;
    bytes -= written;
  }
  return bytes == 0;
}

// One task serves every playback and waits here between them, so its stack is
// allocated once per module power-up instead of once per track or page.
void playbackTask(void*) {
  int16_t mono[CHUNK_SAMPLES];
  int32_t slots[CHUNK_SAMPLES * 2];
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const auto tx = metalio::audioBus().tx;
    // Lead with silence so the speaker amplifier is raised on a running line.
    memset(slots, 0, sizeof(slots));
    bool ok = writeAll(tx, slots, sizeof(slots));
    while (ok && !state.stopRequested) {
      const size_t count = state.source(state.context, mono, CHUNK_SAMPLES);
      if (count == 0 || count > CHUNK_SAMPLES) break;
      const uint8_t volume = state.volume.load();
      for (size_t i = 0; i < count; ++i) {
        slots[i * 2] = slots[i * 2 + 1] = metalio::outputSample(mono[i], volume);
      }
      ok = writeAll(tx, slots, count * 2 * sizeof(int32_t));
    }
    state.playing = false;
  }
}

// Ends the current playback, whoever started it, and waits until the task is
// back at its wait: one source call plus one bus write at most.
void stopPlayback() {
  if (!state.acquired) return;
  state.stopRequested = true;
  while (state.playing) vTaskDelay(pdMS_TO_TICKS(1));
  setAmplifier(false);
  metalio::stopAudio(&state, false);
}

void handleReply(const char* line) {
  btaudio::Device found;
  switch (btaudio::classify(line, found)) {
    case btaudio::Reply::DeviceFound: {
      for (size_t i = 0; i < state.deviceCount; ++i) {
        if (strcmp(state.devices[i].address, found.address) == 0) return;
      }
      if (state.deviceCount < HalAudio::MAX_DEVICES) state.devices[state.deviceCount++] = found;
      break;
    }
    case btaudio::Reply::ScanDone:
      state.scanning = false;
      break;
    case btaudio::Reply::Connecting:
      state.link = HalAudio::Link::Connecting;
      state.linkDeadline = millis() + CONNECT_TIMEOUT_MS;
      break;
    case btaudio::Reply::Connected:
      state.link = HalAudio::Link::Connected;
      LOG_INF(TAG, "Bluetooth device connected");
      break;
    case btaudio::Reply::ConnectFailed:
      state.link = HalAudio::Link::Failed;
      break;
    case btaudio::Reply::ScanStarted:
    case btaudio::Reply::Other:
      break;
  }
}

}  // namespace

bool HalAudio::play(const Source source, void* context) {
  if (!source || !context) return false;
  stopPlayback();
  // The previous owner has lost the output even if this start fails.
  state.context = nullptr;
  if (!ensureAcquired()) return false;
  // Core 0, away from the Arduino loop on core 1, like the SDK AudioManager.
  if (!state.task && xTaskCreatePinnedToCore(playbackTask, "audio_out", TASK_STACK_BYTES, nullptr, TASK_PRIORITY,
                                             &state.task, 0) != pdPASS) {
    LOG_ERR(TAG, "Audio task did not start (%u byte stack)", static_cast<unsigned>(TASK_STACK_BYTES));
    state.task = nullptr;
    return false;
  }
  if (!metalio::startAudio(&state, false)) return false;
  state.source = source;
  state.context = context;
  state.stopRequested = false;
  state.playing = true;
  xTaskNotifyGive(state.task);
  if (state.moduleRoute == Route::Speaker) {
    // The task leads with 16 ms of silence; raising the amplifier on an idle
    // line pops.
    vTaskDelay(pdMS_TO_TICKS(40));
    setAmplifier(true);
  }
  return true;
}

void HalAudio::stop(const void* owner) {
  if (state.context != owner) return;
  stopPlayback();
  state.context = nullptr;
}

bool HalAudio::playing() const { return state.playing; }

bool HalAudio::playing(const void* owner) const { return state.playing && state.context == owner; }

bool HalAudio::owns(const void* owner) const { return owner != nullptr && state.context == owner; }

void HalAudio::powerDown() {
  if (!state.acquired) return;
  stopPlayback();
  state.context = nullptr;
  if (state.task) {
    // The task is parked at its wait and holds nothing.
    vTaskDelete(state.task);
    state.task = nullptr;
  }
  // Leave the module in speaker mode so its radio is not left transmitting.
  // The selected route is kept for the next play() or wake().
  const Route selected = state.wantedRoute;
  state.wantedRoute = Route::Speaker;
  applyRoute();
  state.wantedRoute = selected;
  metalio::releaseAudio(&state, false);
  state.acquired = false;
  state.link = Link::Idle;
  state.scanning = false;
}

void HalAudio::setVolume(const uint8_t percent) { state.volume = percent > 100 ? 100 : percent; }

void HalAudio::setRoute(const Route route) {
  if (state.wantedRoute == route) return;
  state.wantedRoute = route;
  if (!state.acquired) return;
  // Whoever was playing sees owns() turn false and decides what to do next.
  stopPlayback();
  state.context = nullptr;
  applyRoute();
}

HalAudio::Route HalAudio::route() const { return state.wantedRoute; }

bool HalAudio::wake() { return ensureAcquired(); }

void HalAudio::poll() {
  if (!state.acquired) return;
  if (!state.playing) setAmplifier(false);  // playback ended on its own
  auto& uart = metalio::audioBus().uart;
  while (uart.available() > 0) {
    const char c = static_cast<char>(uart.read());
    if (c != '\r' && c != '\n') {
      if (state.lineLength + 1 < sizeof(state.line)) state.line[state.lineLength++] = c;
      continue;
    }
    if (state.lineLength == 0) continue;
    state.line[state.lineLength] = '\0';
    state.lineLength = 0;
    handleReply(state.line);
  }
  const uint32_t now = millis();
  if (state.scanning && static_cast<int32_t>(now - state.scanDeadline) >= 0) state.scanning = false;
  if (state.link == Link::Connecting && static_cast<int32_t>(now - state.linkDeadline) >= 0) {
    state.link = Link::Failed;
  }
}

bool HalAudio::startScan() {
  if (state.wantedRoute != Route::Bluetooth || !ensureAcquired()) return false;
  if (!sendCommand("AT+INQUIRING\r\n")) return false;
  state.deviceCount = 0;
  state.scanning = true;
  state.scanDeadline = millis() + SCAN_TIMEOUT_MS;
  return true;
}

bool HalAudio::connect(const char* address) {
  if (state.wantedRoute != Route::Bluetooth || !ensureAcquired()) return false;
  if (strlen(address) != btaudio::ADDRESS_LENGTH) return false;
  char command[32];
  snprintf(command, sizeof(command), "AT+CONNECT=%s\r\n", address);
  if (!sendCommand(command)) return false;
  state.link = Link::Connecting;
  state.linkDeadline = millis() + CONNECT_TIMEOUT_MS;
  return true;
}

HalAudio::Link HalAudio::link() const { return state.link; }

bool HalAudio::scanning() const { return state.scanning; }

size_t HalAudio::deviceCount() const { return state.deviceCount; }

const btaudio::Device& HalAudio::device(const size_t index) const {
  return state.devices[index < state.deviceCount ? index : 0];
}

#else  // FREEINK_DEVICE_METALIO_EINK4

namespace {
const btaudio::Device NO_DEVICE = {};
}

bool HalAudio::play(Source, void*) { return false; }
void HalAudio::stop(const void*) {}
bool HalAudio::playing() const { return false; }
bool HalAudio::playing(const void*) const { return false; }
bool HalAudio::owns(const void*) const { return false; }
void HalAudio::powerDown() {}
void HalAudio::setVolume(uint8_t) {}
void HalAudio::setRoute(Route) {}
HalAudio::Route HalAudio::route() const { return Route::Speaker; }
bool HalAudio::wake() { return false; }
void HalAudio::poll() {}
bool HalAudio::startScan() { return false; }
bool HalAudio::connect(const char*) { return false; }
HalAudio::Link HalAudio::link() const { return Link::Idle; }
bool HalAudio::scanning() const { return false; }
size_t HalAudio::deviceCount() const { return 0; }
const btaudio::Device& HalAudio::device(size_t) const { return NO_DEVICE; }

#endif  // FREEINK_DEVICE_METALIO_EINK4
