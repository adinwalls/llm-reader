#pragma once

#include "activities/UiListActivity.h"
#include "audio/MusicPlayer.h"

// Track list and transport controls for the music player. Playback belongs to
// music:: and continues after this screen closes.
class MusicActivity final : public UiListActivity {
 public:
  explicit MusicActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity("Music", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;

 private:
  static constexpr int ROW_PLAY_PAUSE = 0;
  static constexpr int ROW_NEXT = 1;
  static constexpr int ROW_VOLUME = 2;
  static constexpr int ROW_OUTPUT = 3;
  static constexpr int FIXED_ROWS = 4;

  // An empty folder shows one explanatory row in place of the tracks.
  int listCount() const override {
    return FIXED_ROWS + (music::trackCount() > 0 ? static_cast<int>(music::trackCount()) : 1);
  }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  const char* headerTitle() const override;

  freeink::ui::ListItem rowItems[FIXED_ROWS + music::MAX_TRACKS]{};
  char volumeText[8] = "";
  // Last state painted, so a track change repaints the list.
  music::State shownState = music::State::Stopped;
  int shownTrack = -1;
};
