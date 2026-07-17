#pragma once

#include <array>
#include <string>
#include <vector>

// Daily Wordle word + game state cached on the SD card. The word is fetched by
// WordleSyncActivity over Wi-Fi (NYT's public daily-word JSON); the game state
// is saved by WordleGameActivity so a puzzle survives sleep/navigation and a
// finished board can be shown on the home Wordle page.
namespace WordleStore {

constexpr char WORDLE_DIR[] = "/Wordle";
constexpr char WORD_FILE[] = "/Wordle/word.txt";    // line 1: YYYY-MM-DD, line 2: solution
constexpr char STATE_FILE[] = "/Wordle/state.txt";  // line 1: YYYY-MM-DD, then one guess per line
constexpr char WORDS_FILE[] = "/Wordle/words.bin";  // sorted 5-byte records (NYT valid-guess list)
constexpr int WORD_LEN = 5;
constexpr int MAX_GUESSES = 6;

enum class LetterState : uint8_t { Empty, Absent, Present, Correct };

// Standard Wordle evaluation with duplicate-letter handling.
std::array<LetterState, WORD_LEN> evaluate(const std::string& guess, const std::string& solution);

// Persist the day's word. Overwrites any previous word.
bool saveWord(const std::string& isoDate, const std::string& solution);

// Load the cached word. Returns false if none cached or the file is malformed.
bool loadWord(std::string& isoDate, std::string& solution);

// Saved progress for one day's puzzle. `current` is the unsubmitted partial
// guess (may be empty); a full row is only ever in `guesses`.
struct GameState {
  std::string isoDate;
  std::vector<std::string> guesses;
  std::string current;
};

// Persist/replace today's game state.
bool saveState(const GameState& state);

// Load state. Returns false if none saved, malformed, or (important) the saved
// date doesn't match `expectIsoDate` — a stale state from yesterday is ignored
// so a fresh word always starts a fresh board.
bool loadState(const std::string& expectIsoDate, GameState& state);

// True if `word` is in the valid-guess list (binary search over the sorted
// WORDS_FILE on SD; ~14 tiny reads). Returns true when the list file is
// missing, so gameplay isn't blocked on an unprovisioned card.
bool isValidWord(const std::string& word);

}  // namespace WordleStore
