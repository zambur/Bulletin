#pragma once

// Fetch the day's Wordle word and cache it via WordleStore. Shared by the
// manual WordleSyncActivity and the headless auto-sync. WiFi must already be
// connected; performs an NTP sync to learn the date (applying the user's
// clock UTC offset so "today" is the LOCAL date NYT keys the puzzle to).
namespace WordleFetch {

bool fetchToday();

}  // namespace WordleFetch
