#pragma once

#include <array>
#include <string>
#include <vector>

#include "activities/Activity.h"
#include "util/WordleStore.h"

class GfxRenderer;

// A Wordle clone. Loads the day's cached word (fetched by WordleSyncActivity)
// and any saved progress for it, presents a 6x5 grid and an on-screen QWERTY
// keyboard navigated with the buttons. Progress is persisted on every submit
// and on exit, so sleep/navigation resumes mid-puzzle and a finished board can
// be shown on the home Wordle page. Fork-only feature (games are out of scope
// upstream per SCOPE.md).
class WordleGameActivity final : public Activity {
  using LetterState = WordleStore::LetterState;

  std::string wordDate;   // ISO date of the loaded word (keys the saved state)
  std::string solution;   // 5 lowercase letters
  bool hasWord = false;   // false -> show "sync first" message
  std::vector<std::string> guesses;  // submitted guesses
  std::string current;    // guess being typed (0..WORD_LEN)
  bool gameOver = false;
  bool won = false;
  // Modal message shown via GUI.drawPopup over the board (rejected guesses,
  // win/lose). Non-empty = visible; dismissed with Back.
  std::string popupMessage;

  // Keyboard cursor
  int kbRow = 0;
  int kbCol = 0;
  bool confirmLongHandled = false;  // long-press Confirm submits the word once

  // Best-known state per A-Z key, for coloring the keyboard.
  std::array<LetterState, 26> keyState;

  void refreshDerivedState();  // keyState + gameOver/won recomputed from guesses
  void persistState() const;
  void pressSelectedKey();
  void submitGuess();
  void addLetter(char c);
  void showPopup(const std::string& msg);
  std::string endGameMessage() const;

  void drawKeyboard(int screenW, int y);

 public:
  // Draw a Wordle board (grid + submitted/current letters). Shared with the
  // home Wordle page, which shows the board without the keyboard.
  static void drawBoard(GfxRenderer& renderer, int originX, int originY, int cell, int gap,
                        const std::vector<std::string>& guesses, const std::string& current,
                        const std::string& solution);

  // The canonical board placement below the page heading. Both the home page
  // preview and the in-game render use this, so entering the game never shifts
  // the board — the keyboard just appears beneath it. Returns the grid bottom y.
  static int drawBoardStandard(GfxRenderer& renderer, int screenW, const std::vector<std::string>& guesses,
                               const std::string& current, const std::string& solution);

  WordleGameActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("WordleGame", renderer, mappedInput) {
    keyState.fill(LetterState::Empty);
  }
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};
