#pragma once

#include <string>
#include <vector>

#include "activities/Activity.h"
#include "util/NewsFeedStore.h"

// Manual news sync: connects to WiFi (reusing the normal selection flow, like
// ClockSyncActivity), then for every saved OPDS server searches each /News
// publication by name, downloads the newest issue not yet on the SD card into
// the publication's folder, and prunes old issues. The future timed auto-sync
// reuses this same engine with a different trigger.
class NewsSyncActivity final : public Activity {
  enum class State : uint8_t { CONNECTING, SYNCING, DONE, FAILED };

  State state = State::CONNECTING;
  bool syncStarted = false;
  bool shouldTearDownWifiOnExit = false;
  std::vector<NewsFeed> feeds;
  // One status line per feed, rendered as the sync progresses
  std::vector<std::string> feedStatus;
  int downloadedCount = 0;

  void launchWifiSelection();
  void runSync();
  void drawProgress();

 public:
  NewsSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("NewsSync", renderer, mappedInput) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};
