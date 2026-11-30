#pragma once

#include <HalAudio.h>

#include "activities/UiListActivity.h"

// Chooses between the speaker and a Bluetooth speaker or headset, and scans
// for and connects one.
class BluetoothAudioActivity final : public UiListActivity {
 public:
  explicit BluetoothAudioActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity("BluetoothAudio", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;

 private:
  static constexpr int ROW_USE_BLUETOOTH = 0;
  static constexpr int ROW_SCAN = 1;
  static constexpr int FIXED_ROWS = 2;

  int listCount() const override { return FIXED_ROWS + static_cast<int>(Audio.deviceCount()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  const char* headerTitle() const override;

  freeink::ui::ListItem rowItems[FIXED_ROWS + HalAudio::MAX_DEVICES]{};
  // Last state painted, so module replies repaint the list.
  HalAudio::Link shownLink = HalAudio::Link::Idle;
  bool shownScanning = false;
  size_t shownDevices = 0;
  // A scan was started on this visit, so an empty list means none were found.
  bool scanned = false;
};
