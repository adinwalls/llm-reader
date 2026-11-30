#pragma once

// Shared audio settings for Read Aloud and the music player: volume and the
// speaker / Bluetooth choice, persisted in CrossPointSettings.

#include <cstdint>

namespace audiocontrol {

inline constexpr uint8_t VOLUME_STEP = 10;

// Pushes the persisted volume and output choice to the audio hardware layer.
void applySettings();

// Raises or lowers the volume one step and saves it.
void stepVolume(bool up);

// Switches between the speaker and Bluetooth and saves the choice.
void setBluetoothOutput(bool bluetooth);

// Powers the audio module down unless something is playing or a Bluetooth
// device is connected. Call when playback stops for good.
void releaseIfIdle();

}  // namespace audiocontrol
