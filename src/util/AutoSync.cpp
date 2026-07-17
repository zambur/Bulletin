#include "AutoSync.h"

#include <Arduino.h>
#include <HalClock.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <Logging.h>
#include <WiFi.h>
#include <esp_sleep.h>

#include "CrossPointSettings.h"
#include "NewsFeedStore.h"
#include "NewsSyncEngine.h"
#include "WifiCredentialStore.h"
#include "WordleFetch.h"

namespace {

// Signed UTC offset in minutes from the biased quarter-hour setting.
int utcOffsetMinutes() {
  uint8_t biased = SETTINGS.clockUtcOffsetQ;
  if (biased > 104) biased = 104;
  return (static_cast<int>(biased) - 48) * 15;
}

// Minutes from now (wall clock) until the next target local time, or -1 if
// the wall clock is unavailable. Range [1, 24*60].
int minutesUntilTarget() {
  uint8_t h, m;
  if (!halClock.getTime(h, m)) {
    return -1;
  }
  // DS3231 stores UTC; convert both sides to local minutes-of-day.
  const int nowLocal =
      ((static_cast<int>(h) * 60 + static_cast<int>(m) + utcOffsetMinutes()) % (24 * 60) + 24 * 60) % (24 * 60);
  const int target = AutoSync::SYNC_HOUR * 60 + AutoSync::SYNC_MINUTE;
  int delta = target - nowLocal;
  if (delta <= 0) delta += 24 * 60;
  return delta;
}

// Connect to the last-used saved WiFi network. Returns true when connected.
bool connectSavedWifi() {
  WIFI_STORE.loadFromFile();
  const std::string ssid = WIFI_STORE.getLastConnectedSsid();
  const WifiCredential* cred = ssid.empty() ? nullptr : WIFI_STORE.findCredential(ssid);
  if (!cred) {
    LOG_ERR("ASYN", "No saved WiFi credential to auto-connect");
    return false;
  }

  LOG_INF("ASYN", "Connecting to %s", cred->ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.begin(cred->ssid.c_str(), cred->password.c_str());
  const unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(250);
  }
  if (WiFi.status() != WL_CONNECTED) {
    LOG_ERR("ASYN", "WiFi connect timed out");
    return false;
  }
  LOG_INF("ASYN", "Connected, IP %s", WiFi.localIP().toString().c_str());
  return true;
}

[[noreturn]] void rearmAndSleep() {
  AutoSync::armTimerWake();
  powerManager.startDeepSleep(gpio);
  while (true) {}  // unreachable; startDeepSleep does not return
}

}  // namespace

namespace AutoSync {

void armTimerWake() {
  if (!ENABLED) return;
  const int minutes = minutesUntilTarget();
  if (minutes <= 0) {
    LOG_INF("ASYN", "Wall clock unavailable; timer wake not armed");
    return;
  }
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(minutes) * 60ULL * 1000000ULL);
  LOG_INF("ASYN", "Timer wake armed: %dh%02dm from now", minutes / 60, minutes % 60);
}

bool isTimerWake() { return ENABLED && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER; }

void runHeadless() {
  LOG_INF("ASYN", "Timer wake: starting headless sync");

  // Battery guard: skip today rather than drain a low battery on WiFi.
  const uint16_t battery = powerManager.getBatteryPercentage();
  if (battery < MIN_BATTERY_PCT) {
    LOG_INF("ASYN", "Battery %u%% below %d%%, skipping sync", battery, MIN_BATTERY_PCT);
    rearmAndSleep();
  }

  // Drift guard: the esp sleep timer runs on the RC slow clock and drifts.
  // minutesUntilTarget() is in [1, 1440]: a small value means we woke a little
  // early (fine), a value near 1440 means we're at/just past the target (fine),
  // anything in between means we woke way off — re-sleep for the remainder,
  // letting the DS3231 wall clock correct the timer's drift.
  const int minutes = minutesUntilTarget();
  if (minutes > 20 && minutes < 24 * 60 - 20) {
    LOG_INF("ASYN", "Woke off-target (%d min to target); re-sleeping", minutes);
    rearmAndSleep();
  }

  if (!connectSavedWifi()) {
    rearmAndSleep();
  }

  // News first (bigger transfer), then the wordle word.
  const auto feeds = NewsFeedStore::scanFeeds();
  if (!feeds.empty()) {
    const bool ok = NewsSyncEngine::run(feeds, nullptr, nullptr);
    LOG_INF("ASYN", "News sync %s (%d feeds)", ok ? "done" : "failed", static_cast<int>(feeds.size()));
  }
  const bool wordleOk = WordleFetch::fetchToday();
  LOG_INF("ASYN", "Wordle fetch %s", wordleOk ? "done" : "failed");

  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);

  LOG_INF("ASYN", "Headless sync complete; sleeping");
  rearmAndSleep();
}

}  // namespace AutoSync
