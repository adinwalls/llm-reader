#include "AudioControl.h"

#include <HalAudio.h>

#include <algorithm>

#include "CrossPointSettings.h"

namespace audiocontrol {

void applySettings() {
  Audio.setVolume(SETTINGS.audioVolume);
  Audio.setRoute(SETTINGS.audioBluetooth ? HalAudio::Route::Bluetooth : HalAudio::Route::Speaker);
}

void stepVolume(const bool up) {
  const int volume = std::clamp(static_cast<int>(SETTINGS.audioVolume) + (up ? VOLUME_STEP : -VOLUME_STEP), 0, 100);
  if (volume == SETTINGS.audioVolume) return;
  SETTINGS.audioVolume = static_cast<uint8_t>(volume);
  Audio.setVolume(SETTINGS.audioVolume);
  SETTINGS.saveToFile();
}

void setBluetoothOutput(const bool bluetooth) {
  if ((SETTINGS.audioBluetooth != 0) == bluetooth) return;
  SETTINGS.audioBluetooth = bluetooth ? 1 : 0;
  SETTINGS.saveToFile();
  applySettings();
}

void releaseIfIdle() {
  if (Audio.playing()) return;
  // Rejoining takes seconds, so a live Bluetooth link is kept until the device sleeps.
  if (Audio.route() == HalAudio::Route::Bluetooth && Audio.link() == HalAudio::Link::Connected) return;
  Audio.powerDown();
}

}  // namespace audiocontrol
