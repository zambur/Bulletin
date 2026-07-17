#pragma once

// Daily automatic sync via RTC timer wake.
//
// enterDeepSleep() calls armTimerWake() so the chip wakes itself at the target
// local time. setup() checks isTimerWake() early and diverts into
// runHeadless(): battery/time guards, saved-WiFi connect, news + wordle sync,
// re-arm, and straight back to deep sleep. The display is never touched — the
// e-ink panel keeps showing the sleep screen through the whole cycle, so the
// user never notices; fresh content is simply there on the next manual wake.
//
// v1 keeps configuration as compile-time constants (fork feature, no settings
// UI yet). The X3's DS3231 provides wall-clock verification on wake; without
// it (X4), the pure RTC timer would drift by minutes/day.
namespace AutoSync {

constexpr bool ENABLED = true;
constexpr int SYNC_HOUR = 6;     // local time, uses SETTINGS.clockUtcOffsetQ
constexpr int SYNC_MINUTE = 45;  // (after the Mac's 6:30 fetch has finished)
constexpr int MIN_BATTERY_PCT = 20;

// Arm the RTC timer for the next occurrence of the target local time.
// Call immediately before powerManager.startDeepSleep(). No-op when disabled
// or the wall clock is unavailable.
void armTimerWake();

// True if this boot was caused by the sync timer (not a button or USB).
bool isTimerWake();

// The headless sync cycle. Requires gpio/power/clock/storage/settings/stores
// to be initialized, and the display NOT initialized. Ends in deep sleep.
[[noreturn]] void runHeadless();

}  // namespace AutoSync
