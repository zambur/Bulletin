#include "NewsSyncActivity.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>

#include "OpdsServerStore.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/NewsSyncEngine.h"

void NewsSyncActivity::onEnter() {
  Activity::onEnter();

  feeds = NewsFeedStore::scanFeeds();
  feedStatus.assign(feeds.size(), "");

  if (feeds.empty() || !OPDS_STORE.hasServers()) {
    state = State::FAILED;
    requestUpdate();
    return;
  }

  if (WiFi.status() == WL_CONNECTED) {
    state = State::SYNCING;
    requestUpdate();
  } else {
    launchWifiSelection();
  }
}

void NewsSyncActivity::onExit() {
  Activity::onExit();
  // Same teardown as ClockSyncActivity: if this activity brought WiFi up,
  // restart to clear the heap fragmentation the WiFi stack leaves behind.
  if (shouldTearDownWifiOnExit && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    silentRestartToHomeNews();  // land back on the news page, not page 1
  }
}

void NewsSyncActivity::launchWifiSelection() {
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled || WiFi.status() != WL_CONNECTED) {
                             finish();
                             return;
                           }
                           shouldTearDownWifiOnExit = true;
                           state = State::SYNCING;
                           requestUpdate();
                         });
}

void NewsSyncActivity::loop() {
  if (state != State::SYNCING && mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
  }
}

void NewsSyncActivity::render(RenderLock&&) {
  if (state == State::SYNCING && !syncStarted) {
    syncStarted = true;
    drawProgress();
    runSync();
  }
  drawProgress();
}

// Blocking on the render task, like section builds: progress is repainted
// between network steps via the engine's status callback; the main loop stays
// responsive and a queued Back exits once the sync finishes.
void NewsSyncActivity::runSync() {
  const auto statusCb = [](void* ctx, size_t idx, NewsSyncEngine::FeedStatus st) {
    auto* self = static_cast<NewsSyncActivity*>(ctx);
    const char* text = "";
    switch (st) {
      case NewsSyncEngine::FeedStatus::Searching:
        text = tr(STR_LOADING);
        break;
      case NewsSyncEngine::FeedStatus::Downloading:
        text = tr(STR_DOWNLOADING);
        break;
      case NewsSyncEngine::FeedStatus::Downloaded:
        self->downloadedCount++;
        text = tr(STR_NEWS_SYNC_DONE);
        break;
      case NewsSyncEngine::FeedStatus::UpToDate:
        text = tr(STR_NEWS_UP_TO_DATE);
        break;
      case NewsSyncEngine::FeedStatus::NoIssues:
        text = tr(STR_NEWS_NO_ISSUES);
        break;
      case NewsSyncEngine::FeedStatus::Failed:
        text = tr(STR_NEWS_SYNC_FAILED);
        break;
    }
    if (idx < self->feedStatus.size()) {
      self->feedStatus[idx] = text;
    }
    self->drawProgress();
  };

  const bool anyReachable = NewsSyncEngine::run(feeds, statusCb, this);
  state = anyReachable ? State::DONE : State::FAILED;
  requestUpdate();
}

void NewsSyncActivity::drawProgress() {
  const auto pageWidth = renderer.getScreenWidth();
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_NEWS_SYNC));

  int y = 140;
  const char* headline = state == State::DONE     ? tr(STR_NEWS_SYNC_DONE)
                         : state == State::FAILED ? tr(STR_NEWS_SYNC_FAILED)
                                                  : tr(STR_NEWS_SYNCING);
  renderer.drawCenteredText(UI_12_FONT_ID, y, headline, true, EpdFontFamily::BOLD);
  y += 50;

  for (size_t i = 0; i < feeds.size(); i++) {
    char line[96];
    snprintf(line, sizeof(line), "%s: %s", feeds[i].name.c_str(),
             feedStatus[i].empty() ? "-" : feedStatus[i].c_str());
    renderer.drawCenteredText(UI_10_FONT_ID, y, line, true);
    y += 34;
  }

  if (state == State::DONE || state == State::FAILED) {
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
