#include "MusicActivity.h"

#include <GfxRenderer.h>
#include <HalAudio.h>
#include <I18n.h>

#include <cstdio>
#include <memory>

#include "BluetoothAudioActivity.h"
#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "audio/AudioControl.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

void MusicActivity::onEnter() {
  UiListActivity::onEnter();
  music::scan();
}

void MusicActivity::onExit() {
  music::release();
  Activity::onExit();
}

const char* MusicActivity::headerTitle() const { return tr(STR_MUSIC); }

bool MusicActivity::handleCustomInput() {
  // On this screen the volume keys set the volume rather than move the selection.
  const bool up = mappedInput.wasReleased(MappedInputManager::Button::Up);
  const bool down = mappedInput.wasReleased(MappedInputManager::Button::Down);
  if (up || down) {
    audiocontrol::stepVolume(up);
    requestUpdate();
    return true;
  }
  if (mappedInput.isPressed(MappedInputManager::Button::Up) ||
      mappedInput.isPressed(MappedInputManager::Button::Down)) {
    return true;
  }
  if (music::state() != shownState || music::currentTrack() != shownTrack) requestUpdate();
  return false;
}

void MusicActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  switch (index) {
    case ROW_PLAY_PAUSE:
      if (music::state() == music::State::Stopped) {
        music::play(0);
      } else {
        music::togglePause();
      }
      break;
    case ROW_NEXT:
      music::next();
      break;
    case ROW_VOLUME:
      // Touch has no volume keys: each tap is one step up, wrapping to quiet.
      if (SETTINGS.audioVolume >= 100) {
        SETTINGS.audioVolume = 0;
      }
      audiocontrol::stepVolume(true);
      break;
    case ROW_OUTPUT:
      startActivityForResult(std::make_unique<BluetoothAudioActivity>(renderer, mappedInput),
                             [this](const ActivityResult&) { requestUpdate(); });
      return;
    default:
      music::play(static_cast<size_t>(index - FIXED_ROWS));
      break;
  }
  requestUpdate();
}

void MusicActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  shownState = music::state();
  shownTrack = music::currentTrack();
  const int tracks = static_cast<int>(music::trackCount());
  const int rows = listCount();
  for (int i = 0; i < rows; ++i) {
    rowItems[i] = {};
    rowItems[i].actionValue = static_cast<int16_t>(i);
  }

  rowItems[ROW_PLAY_PAUSE].label = tr(STR_MUSIC_PLAY_PAUSE);
  if (shownState != music::State::Stopped) {
    rowItems[ROW_PLAY_PAUSE].value = shownState == music::State::Playing ? tr(STR_MUSIC_PLAYING) : tr(STR_MUSIC_PAUSED);
  }
  rowItems[ROW_PLAY_PAUSE].enabled = tracks > 0;
  rowItems[ROW_NEXT].label = tr(STR_MUSIC_NEXT);
  rowItems[ROW_NEXT].enabled = tracks > 0;
  snprintf(volumeText, sizeof(volumeText), "%u%%", static_cast<unsigned>(SETTINGS.audioVolume));
  rowItems[ROW_VOLUME].label = tr(STR_AUDIO_VOLUME);
  rowItems[ROW_VOLUME].value = volumeText;
  rowItems[ROW_OUTPUT].label = tr(STR_AUDIO_OUTPUT);
  rowItems[ROW_OUTPUT].value = SETTINGS.audioBluetooth ? tr(STR_AUDIO_BLUETOOTH) : tr(STR_AUDIO_SPEAKER);

  if (tracks == 0) {
    rowItems[FIXED_ROWS].label = tr(STR_MUSIC_EMPTY);
    rowItems[FIXED_ROWS].enabled = false;
  }
  for (int i = 0; i < tracks; ++i) {
    auto& row = rowItems[FIXED_ROWS + i];
    row.label = music::trackName(static_cast<size_t>(i));
    row.bold = i == shownTrack;
  }

  fui::ListProps props;
  props.items = rowItems;
  props.count = static_cast<uint16_t>(rows);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  syncListViewport(screen, props);
  screen.list(props);
}
