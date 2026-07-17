#include "WordleGameActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <cctype>
#include <cstring>

#include "HomeActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
// QWERTY rows. The bottom row is ENTER + letters + DEL, encoded with sentinels.
constexpr char KEY_ENTER = 1;
constexpr char KEY_DEL = 2;
const char* const KB_ROWS[3] = {"qwertyuiop", "asdfghjkl", "\1zxcvbnm\2"};
constexpr int KB_ROW_COUNT = 3;

int rowLen(int r) { return static_cast<int>(strlen(KB_ROWS[r])); }
char keyAt(int r, int c) { return KB_ROWS[r][c]; }
}  // namespace

void WordleGameActivity::onEnter() {
  Activity::onEnter();
  hasWord = WordleStore::loadWord(wordDate, solution);
  if (hasWord) {
    // Resume any saved progress for THIS word (stale dates are rejected by the store).
    WordleStore::GameState saved;
    if (WordleStore::loadState(wordDate, saved)) {
      guesses = std::move(saved.guesses);
      current = std::move(saved.current);
      LOG_INF("WRDL", "Resumed state: %d guesses", static_cast<int>(guesses.size()));
    }
    refreshDerivedState();
  } else {
    LOG_INF("WRDL", "No cached word; prompting to sync");
  }
  requestUpdate();
}

void WordleGameActivity::onExit() {
  // Persist on the way out so sleep or page navigation resumes mid-puzzle.
  if (hasWord) persistState();
  Activity::onExit();
}

void WordleGameActivity::persistState() const {
  WordleStore::GameState st;
  st.isoDate = wordDate;
  st.guesses = guesses;
  st.current = current;
  WordleStore::saveState(st);
}

void WordleGameActivity::refreshDerivedState() {
  keyState.fill(LetterState::Empty);
  won = false;
  for (const auto& g : guesses) {
    const auto states = WordleStore::evaluate(g, solution);
    for (int i = 0; i < WordleStore::WORD_LEN; i++) {
      const int k = g[i] - 'a';
      if (static_cast<uint8_t>(states[i]) > static_cast<uint8_t>(keyState[k])) {
        keyState[k] = states[i];
      }
    }
    if (g == solution) won = true;
  }
  gameOver = won || static_cast<int>(guesses.size()) >= WordleStore::MAX_GUESSES;
}

void WordleGameActivity::showPopup(const std::string& msg) {
  popupMessage = msg;
  requestUpdate();
}

std::string WordleGameActivity::endGameMessage() const {
  if (won) return tr(STR_WORDLE_WON);
  std::string up = solution;
  for (auto& ch : up) ch = static_cast<char>(std::toupper(ch));
  return std::string(tr(STR_WORDLE_LOST)) + " " + up;
}

void WordleGameActivity::addLetter(char c) {
  if (current.size() < WordleStore::WORD_LEN) {
    current += c;
    requestUpdate();
  }
}

void WordleGameActivity::submitGuess() {
  if (static_cast<int>(current.size()) < WordleStore::WORD_LEN) {
    showPopup(tr(STR_WORDLE_NOT_ENOUGH));
    return;
  }
  // Dictionary check (NYT valid-guess list on SD). The day's solution is
  // always accepted even if the list on the card is stale.
  if (current != solution && !WordleStore::isValidWord(current)) {
    showPopup(tr(STR_WORDLE_NOT_A_WORD));
    return;
  }
  guesses.push_back(current);
  current.clear();
  refreshDerivedState();
  persistState();  // durable after every submitted row
  if (gameOver) {
    showPopup(endGameMessage());
  }
  requestUpdate();
}

void WordleGameActivity::pressSelectedKey() {
  const char k = keyAt(kbRow, kbCol);
  if (k == KEY_ENTER) {
    submitGuess();
  } else if (k == KEY_DEL) {
    if (!current.empty()) {
      current.pop_back();
      requestUpdate();
    }
  } else {
    addLetter(k);
  }
}

void WordleGameActivity::loop() {
  // Popup is modal: Back dismisses it, everything else is swallowed so a
  // stray press can't type letters underneath it.
  if (!popupMessage.empty()) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      popupMessage.clear();
      requestUpdate();
    }
    return;
  }

  // Back exits the game (returns to the home Wordle page).
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return;
  }

  if (gameOver) {
    // Any confirm after the game ends also exits.
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) finish();
    return;
  }
  if (!hasWord) return;

  // Keyboard navigation: front Left/Right move within a row, side Up/Down move
  // between rows, Confirm presses the key. Clamp the column when rows differ in length.
  if (mappedInput.wasPressed(MappedInputManager::Button::Right)) {
    kbCol = (kbCol + 1) % rowLen(kbRow);
    requestUpdate();
  } else if (mappedInput.wasPressed(MappedInputManager::Button::Left)) {
    kbCol = (kbCol - 1 + rowLen(kbRow)) % rowLen(kbRow);
    requestUpdate();
  } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    kbRow = (kbRow + 1) % KB_ROW_COUNT;
    if (kbCol >= rowLen(kbRow)) kbCol = rowLen(kbRow) - 1;
    requestUpdate();
  } else if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
    kbRow = (kbRow - 1 + KB_ROW_COUNT) % KB_ROW_COUNT;
    if (kbCol >= rowLen(kbRow)) kbCol = rowLen(kbRow) - 1;
    requestUpdate();
  }

  // Press-and-hold Confirm submits the current word (no need to navigate to
  // ENTER); a short press presses the highlighted key on release.
  constexpr unsigned long SUBMIT_HOLD_MS = 600;
  if (mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() >= SUBMIT_HOLD_MS && !confirmLongHandled) {
    confirmLongHandled = true;
    submitGuess();
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    const bool wasLongPress = confirmLongHandled;
    confirmLongHandled = false;
    if (!wasLongPress) {
      pressSelectedKey();
    }
  }
}

void WordleGameActivity::drawBoard(GfxRenderer& renderer, const int originX, const int originY, const int cell,
                                   const int gap, const std::vector<std::string>& guesses,
                                   const std::string& current, const std::string& solution) {
  for (int row = 0; row < WordleStore::MAX_GUESSES; row++) {
    // Determine this row's letters and states.
    std::string letters;
    std::array<WordleStore::LetterState, WordleStore::WORD_LEN> states;
    states.fill(WordleStore::LetterState::Empty);
    if (row < static_cast<int>(guesses.size())) {
      letters = guesses[row];
      states = WordleStore::evaluate(letters, solution);
    } else if (row == static_cast<int>(guesses.size())) {
      letters = current;  // the in-progress guess (no state yet)
    }

    for (int col = 0; col < WordleStore::WORD_LEN; col++) {
      const int x = originX + col * (cell + gap);
      const int y = originY + row * (cell + gap);
      const auto st = states[col];

      // Cell background by state.
      if (st == WordleStore::LetterState::Correct) {
        renderer.fillRect(x, y, cell, cell, true);  // solid black
      } else if (st == WordleStore::LetterState::Present) {
        renderer.fillRectDither(x, y, cell, cell, Color::LightGray);  // stippled gray
        renderer.drawRect(x, y, cell, cell, true);
      } else {
        renderer.drawRect(x, y, cell, cell, true);  // outline only
      }

      // Letter, centered in the cell. White on the black (correct) cells.
      if (col < static_cast<int>(letters.size())) {
        char up[2] = {static_cast<char>(std::toupper(letters[col])), 0};
        const int fontId = NOTOSANS_18_FONT_ID;
        const int tw = renderer.getTextWidth(fontId, up, EpdFontFamily::BOLD);
        const int th = renderer.getTextHeight(fontId);
        const bool blackText = (st != WordleStore::LetterState::Correct);
        renderer.drawText(fontId, x + (cell - tw) / 2, y + (cell - th) / 2, up, blackText, EpdFontFamily::BOLD);
      }
    }
  }
}

int WordleGameActivity::drawBoardStandard(GfxRenderer& renderer, const int screenW,
                                          const std::vector<std::string>& guesses, const std::string& current,
                                          const std::string& solution) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int gap = 6;
  const int sideMargin = 24;
  int cell = (screenW - 2 * sideMargin - (WordleStore::WORD_LEN - 1) * gap) / WordleStore::WORD_LEN;
  if (cell > 76) cell = 76;
  const int gridW = WordleStore::WORD_LEN * cell + (WordleStore::WORD_LEN - 1) * gap;
  const int originX = (screenW - gridW) / 2;
  const int originY = metrics.topPadding + metrics.headerHeight + 10;
  drawBoard(renderer, originX, originY, cell, gap, guesses, current, solution);
  return originY + WordleStore::MAX_GUESSES * (cell + gap);
}

void WordleGameActivity::drawKeyboard(const int screenW, const int y) {
  const int keyH = 44;
  const int keyGap = 4;
  for (int r = 0; r < KB_ROW_COUNT; r++) {
    const int n = rowLen(r);
    // Letter keys are one unit; ENTER/DEL are 1.5 units wide.
    const int unit = (screenW - 8 - (n + 1) * keyGap) / (n + 1);  // +1 slack for wide keys
    int rowW = 0;
    for (int c = 0; c < n; c++) rowW += (keyAt(r, c) <= 2 ? unit * 3 / 2 : unit) + keyGap;
    rowW -= keyGap;
    int x = (screenW - rowW) / 2;
    const int ky = y + r * (keyH + keyGap);

    for (int c = 0; c < n; c++) {
      const char k = keyAt(r, c);
      const bool wide = (k <= 2);
      const int kw = wide ? unit * 3 / 2 : unit;
      const bool sel = (r == kbRow && c == kbCol);

      LetterState st = LetterState::Empty;
      const char* label = nullptr;
      char lab[2] = {0, 0};
      if (k == KEY_ENTER) {
        label = tr(STR_WORDLE_ENTER);
      } else if (k == KEY_DEL) {
        label = tr(STR_WORDLE_DEL);
      } else {
        st = keyState[k - 'a'];
        lab[0] = static_cast<char>(std::toupper(k));
        label = lab;
      }

      // Background by known state; selected key gets a bold border.
      if (st == LetterState::Correct) {
        renderer.fillRect(x, ky, kw, keyH, true);
      } else if (st == LetterState::Present) {
        renderer.fillRectDither(x, ky, kw, keyH, Color::LightGray);
        renderer.drawRoundedRect(x, ky, kw, keyH, 1, 4, true);
      } else if (st == LetterState::Absent) {
        renderer.fillRectDither(x, ky, kw, keyH, Color::DarkGray);
      } else {
        renderer.drawRoundedRect(x, ky, kw, keyH, 1, 4, true);
      }
      if (sel) {
        renderer.drawRoundedRect(x, ky, kw, keyH, 3, 4, true);
      }

      const int fontId = UI_12_FONT_ID;
      const int tw = renderer.getTextWidth(fontId, label, EpdFontFamily::BOLD);
      const int th = renderer.getTextHeight(fontId);
      const bool blackText = (st != LetterState::Correct && st != LetterState::Absent);
      renderer.drawText(fontId, x + (kw - tw) / 2, ky + (keyH - th) / 2, label, blackText, EpdFontFamily::BOLD);
      x += kw + keyGap;
    }
  }
}

void WordleGameActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int screenW = renderer.getScreenWidth();
  const int screenH = renderer.getScreenHeight();
  renderer.clearScreen();

  // Same heading as the home Wordle page, so Play doesn't shift the layout.
  HomeActivity::drawPageHeading(renderer, tr(STR_WORDLE), screenW);

  if (!hasWord) {
    renderer.drawCenteredText(UI_12_FONT_ID, screenH / 2 - 20, tr(STR_WORDLE_NO_WORD), true);
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer();
    return;
  }

  const int gridBottom = drawBoardStandard(renderer, screenW, guesses, current, solution);

  if (gameOver) {
    // No input left to give: drop the keyboard and show the result where it
    // stays visible (the transient popup announces it; this line persists).
    renderer.drawCenteredText(NOTOSANS_16_FONT_ID, gridBottom + 10, endGameMessage().c_str(), true,
                              EpdFontFamily::BOLD);
  } else {
    // Keyboard near the bottom.
    const int kbY = screenH - metrics.buttonHintsHeight - (3 * (44 + 4)) - 8;
    drawKeyboard(screenW, kbY);
  }

  const auto labels = gameOver
                          ? mappedInput.mapLabels(tr(STR_BACK), tr(STR_WORDLE_DONE), "", "")
                          : mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();

  // Modal message on top of everything (drawPopup pushes its own refresh).
  if (!popupMessage.empty()) {
    GUI.drawPopup(renderer, popupMessage.c_str());
  }
}
