#include "WordleSyncActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>

#include <ctime>

#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/WordleFetch.h"

void WordleSyncActivity::onEnter() {
  Activity::onEnter();
  if (WiFi.status() == WL_CONNECTED) {
    state = State::Syncing;
  } else {
    launchWifiSelection();
  }
  requestUpdate();
}

void WordleSyncActivity::onExit() {
  Activity::onExit();
  if (shouldTearDownWifiOnExit && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    silentRestartToHomeWordle();  // land back on the wordle page, not page 1
  }
}

void WordleSyncActivity::launchWifiSelection() {
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled || WiFi.status() != WL_CONNECTED) {
                             finish();
                             return;
                           }
                           shouldTearDownWifiOnExit = true;
                           state = State::Syncing;
                           requestUpdate();
                         });
}

void WordleSyncActivity::loop() {
  if (state != State::Syncing && mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
  }
}

void WordleSyncActivity::render(RenderLock&&) {
  if (state == State::Syncing && !syncStarted) {
    syncStarted = true;
    draw();  // show "Syncing..." before the blocking fetch
    runSync();
  }
  draw();
}

void WordleSyncActivity::runSync() {
  // Shared engine (also used by the headless auto-sync).
  if (WordleFetch::fetchToday()) {
    statusLine = tr(STR_WORDLE_SYNC_DONE);
    state = State::Done;
  } else {
    statusLine = tr(STR_WORDLE_SYNC_FAILED);
    state = State::Failed;
  }
}

void WordleSyncActivity::draw() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int screenW = renderer.getScreenWidth();
  const int screenH = renderer.getScreenHeight();
  renderer.clearScreen();
  renderer.drawCenteredText(NOTOSANS_16_FONT_ID, metrics.topPadding + 6, tr(STR_WORDLE_SYNC), true,
                            EpdFontFamily::BOLD);

  const char* line = state == State::Done     ? tr(STR_WORDLE_SYNC_DONE)
                     : state == State::Failed ? tr(STR_WORDLE_SYNC_FAILED)
                                              : tr(STR_WORDLE_SYNCING);
  renderer.drawCenteredText(UI_12_FONT_ID, screenH / 2 - 10, line, true, EpdFontFamily::BOLD);
  (void)screenW;

  if (state == State::Done || state == State::Failed) {
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
