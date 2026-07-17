#pragma once

#include <string>

#include "activities/Activity.h"

// Fetch the day's Wordle word over Wi-Fi and cache it to SD. Mirrors the news
// sync: connect Wi-Fi (reusing the selection flow), NTP for today's date, GET
// NYT's public daily-word JSON, extract the solution, save via WordleStore.
class WordleSyncActivity final : public Activity {
  enum class State : uint8_t { Connecting, Syncing, Done, Failed };

  State state = State::Connecting;
  bool syncStarted = false;
  bool shouldTearDownWifiOnExit = false;
  std::string statusLine;

  void launchWifiSelection();
  void runSync();
  void draw();

 public:
  WordleSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("WordleSync", renderer, mappedInput) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};
