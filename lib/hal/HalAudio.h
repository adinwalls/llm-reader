#pragma once

// Firmware HAL for audio output. Plays mono PCM pulled from a caller-supplied
// source on a dedicated task, through the built-in speaker or, on boards whose
// audio module can transmit, a paired Bluetooth speaker or headset.
//
// Only the Metalio E-Ink 4 has an implementation. On other builds SUPPORTED is
// false, so `if (HalAudio::SUPPORTED)` call sites compile to nothing.

#include <BoardConfig.h>

#include <cstddef>
#include <cstdint>

#include "BtAudioReply.h"

class HalAudio {
 public:
#if FREEINK_DEVICE_METALIO_EINK4
  static constexpr bool SUPPORTED = true;
#else
  static constexpr bool SUPPORTED = false;
#endif

  // The module clocks the bus at this rate; sources must deliver it.
  static constexpr uint32_t SAMPLE_RATE = 16000;
  static constexpr size_t MAX_DEVICES = 8;

  // Fills up to maxSamples mono 16-bit samples and returns the count; 0 ends
  // playback. Runs on the audio task and may read storage through HalFile.
  using Source = size_t (*)(void* context, int16_t* samples, size_t maxSamples);

  enum class Route : uint8_t { Speaker, Bluetooth };
  enum class Link : uint8_t { Idle, Connecting, Connected, Failed };

  static HalAudio& getInstance() { return instance; }

  // Control calls below belong to the main loop task.

  // Starts playing from the source, taking the output over from whoever had
  // it. The non-null context is passed to the source and identifies the owner
  // in the calls below; it must stay valid for as long as owns(context).
  bool play(Source source, void* context);
  // Stops playback and gives the output up, if this owner has it. Returns
  // after the audio task has made its last source call.
  void stop(const void* owner);
  // True while audio is being produced, by anyone or by this owner.
  bool playing() const;
  bool playing(const void* owner) const;
  // True from this owner's play() until its stop(), another owner's play(),
  // a route change or powerDown(). Stays true after its audio has run out.
  bool owns(const void* owner) const;
  // Stops any playback and releases the audio module and its bus.
  void powerDown();

  void setVolume(uint8_t percent);

  // Selects where audio goes. Takes effect now when the module is in use,
  // otherwise on the next play() or wake().
  void setRoute(Route route);
  Route route() const;

  // Brings the module up on the selected route without playing, so a
  // Bluetooth device can be scanned for and connected.
  bool wake();
  // Reads module replies and applies timeouts; call once per main loop pass.
  void poll();
  bool startScan();
  bool connect(const char* address);
  Link link() const;
  bool scanning() const;
  size_t deviceCount() const;
  const btaudio::Device& device(size_t index) const;

 private:
  HalAudio() = default;
  static HalAudio instance;
};

#define Audio HalAudio::getInstance()
