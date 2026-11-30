#include "BluetoothAudioActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "audio/AudioControl.h"
#include "audio/MusicPlayer.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {

const char* linkText(const HalAudio::Link link) {
  switch (link) {
    case HalAudio::Link::Connecting:
      return tr(STR_CONNECTING);
    case HalAudio::Link::Connected:
      return tr(STR_CONNECTED);
    case HalAudio::Link::Failed:
      return tr(STR_CONNECTION_FAILED);
    case HalAudio::Link::Idle:
      break;
  }
  return "";
}

}  // namespace

void BluetoothAudioActivity::onEnter() {
  UiListActivity::onEnter();
  audiocontrol::applySettings();
  // Brings the module up in Bluetooth mode so it can rejoin a known device.
  if (SETTINGS.audioBluetooth) Audio.wake();
}

void BluetoothAudioActivity::onExit() {
  audiocontrol::releaseIfIdle();
  Activity::onExit();
}

const char* BluetoothAudioActivity::headerTitle() const { return tr(STR_AUDIO_OUTPUT); }

bool BluetoothAudioActivity::handleCustomInput() {
  if (Audio.link() != shownLink || Audio.scanning() != shownScanning || Audio.deviceCount() != shownDevices) {
    requestUpdate();
  }
  return false;
}

void BluetoothAudioActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  if (index == ROW_USE_BLUETOOTH) {
    // The route change takes the output from whatever is playing. Music is
    // stopped first so its own clean-up cannot power down the module that
    // is about to be woken on the new route.
    music::stop();
    audiocontrol::setBluetoothOutput(SETTINGS.audioBluetooth == 0);
    scanned = false;
    if (SETTINGS.audioBluetooth) {
      Audio.wake();
    } else {
      audiocontrol::releaseIfIdle();
    }
  } else if (index == ROW_SCAN) {
    if (SETTINGS.audioBluetooth && Audio.startScan()) scanned = true;
  } else if (!Audio.scanning()) {
    // During a scan the list is being rebuilt and a row may have moved.
    const size_t device = static_cast<size_t>(index - FIXED_ROWS);
    if (device < Audio.deviceCount()) Audio.connect(Audio.device(device).address);
  }
  requestUpdate();
}

void BluetoothAudioActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  shownLink = Audio.link();
  shownScanning = Audio.scanning();
  shownDevices = Audio.deviceCount();

  rowItems[ROW_USE_BLUETOOTH] = {};
  rowItems[ROW_USE_BLUETOOTH].label = tr(STR_AUDIO_USE_BLUETOOTH);
  GUI.setCheckboxRow(rowItems[ROW_USE_BLUETOOTH], SETTINGS.audioBluetooth != 0);

  rowItems[ROW_SCAN] = {};
  rowItems[ROW_SCAN].label = tr(STR_AUDIO_SCAN);
  if (shownScanning) {
    rowItems[ROW_SCAN].value = tr(STR_SCANNING);
  } else if (scanned && shownDevices == 0 && shownLink == HalAudio::Link::Idle) {
    rowItems[ROW_SCAN].value = tr(STR_AUDIO_NO_DEVICES);
  } else {
    rowItems[ROW_SCAN].value = linkText(shownLink);
  }
  rowItems[ROW_SCAN].enabled = SETTINGS.audioBluetooth != 0;

  for (size_t i = 0; i < shownDevices; ++i) {
    const auto& device = Audio.device(i);
    auto& row = rowItems[FIXED_ROWS + i];
    row = {};
    row.label = device.name[0] != '\0' ? device.name : device.address;
  }
  const int rows = FIXED_ROWS + static_cast<int>(shownDevices);
  for (int i = 0; i < rows; ++i) rowItems[i].actionValue = static_cast<int16_t>(i);

  fui::ListProps props;
  props.items = rowItems;
  props.count = static_cast<uint16_t>(rows);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  syncListViewport(screen, props);
  screen.list(props);
}
