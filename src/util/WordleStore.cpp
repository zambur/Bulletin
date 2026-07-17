#include "WordleStore.h"

#include <HalStorage.h>
#include <Logging.h>

#include <cctype>
#include <cstring>

namespace {

// Lowercase a-z only; returns empty on anything else. Guards both file parsing
// and the evaluate() index math ('a'-relative) against corrupt content.
std::string cleanWord(const std::string& in, const size_t maxLen) {
  std::string out;
  for (char c : in) {
    if (c == '\r' || c == '\n') break;
    const char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lc < 'a' || lc > 'z') return "";
    out += lc;
    if (out.size() > maxLen) return "";
  }
  return out;
}

std::vector<std::string> readLines(const char* path, size_t maxBytes = 256) {
  std::vector<std::string> lines;
  HalFile f;
  if (!Storage.openFileForRead("WRDL", path, f)) {
    return lines;
  }
  std::string s;
  s.resize(maxBytes);
  const int n = f.read(&s[0], maxBytes);
  f.close();
  if (n <= 0) return lines;
  s.resize(n);

  lines.reserve(WordleStore::MAX_GUESSES + 2);
  size_t start = 0;
  while (start < s.size()) {
    size_t end = s.find('\n', start);
    if (end == std::string::npos) end = s.size();
    std::string line = s.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) lines.push_back(std::move(line));
    start = end + 1;
  }
  return lines;
}

}  // namespace

namespace WordleStore {

std::array<LetterState, WORD_LEN> evaluate(const std::string& guess, const std::string& solution) {
  std::array<LetterState, WORD_LEN> res;
  res.fill(LetterState::Absent);
  int counts[26] = {0};
  for (char c : solution) counts[c - 'a']++;
  // Pass 1: exact positions.
  for (int i = 0; i < WORD_LEN; i++) {
    if (guess[i] == solution[i]) {
      res[i] = LetterState::Correct;
      counts[guess[i] - 'a']--;
    }
  }
  // Pass 2: present-but-misplaced, consuming remaining counts.
  for (int i = 0; i < WORD_LEN; i++) {
    if (res[i] != LetterState::Correct && counts[guess[i] - 'a'] > 0) {
      res[i] = LetterState::Present;
      counts[guess[i] - 'a']--;
    }
  }
  return res;
}

bool saveWord(const std::string& isoDate, const std::string& solution) {
  if (solution.size() != WORD_LEN) {
    LOG_ERR("WRDL", "Refusing to save word of length %d", static_cast<int>(solution.size()));
    return false;
  }
  Storage.mkdir(WORDLE_DIR);
  HalFile f;
  if (!Storage.openFileForWrite("WRDL", WORD_FILE, f)) {
    LOG_ERR("WRDL", "Could not open %s for write", WORD_FILE);
    return false;
  }
  const std::string body = isoDate + "\n" + solution + "\n";
  const size_t written = f.write(reinterpret_cast<const uint8_t*>(body.data()), body.size());
  f.close();
  return written == body.size();
}

bool loadWord(std::string& isoDate, std::string& solution) {
  const auto lines = readLines(WORD_FILE, 64);
  if (lines.size() < 2) return false;
  const std::string word = cleanWord(lines[1], WORD_LEN);
  if (word.size() != WORD_LEN) {
    LOG_ERR("WRDL", "Cached word malformed");
    return false;
  }
  isoDate = lines[0];
  solution = word;
  return true;
}

bool saveState(const GameState& state) {
  Storage.mkdir(WORDLE_DIR);
  HalFile f;
  if (!Storage.openFileForWrite("WRDL", STATE_FILE, f)) {
    LOG_ERR("WRDL", "Could not open %s for write", STATE_FILE);
    return false;
  }
  std::string body = state.isoDate + "\n";
  for (const auto& g : state.guesses) body += g + "\n";
  if (!state.current.empty()) body += state.current + "\n";
  const size_t written = f.write(reinterpret_cast<const uint8_t*>(body.data()), body.size());
  f.close();
  return written == body.size();
}

bool isValidWord(const std::string& word) {
  if (word.size() != WORD_LEN) return false;
  HalFile f;
  if (!Storage.openFileForRead("WRDL", WORDS_FILE, f)) {
    return true;  // no word list on the card: don't block play
  }
  uint32_t lo = 0;
  uint32_t hi = f.size() / WORD_LEN;
  char buf[WORD_LEN];
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (!f.seek(mid * WORD_LEN) || f.read(buf, WORD_LEN) != WORD_LEN) {
      LOG_ERR("WRDL", "Word list read failed at %lu", static_cast<unsigned long>(mid));
      return true;  // fail open
    }
    const int cmp = memcmp(word.data(), buf, WORD_LEN);
    if (cmp == 0) return true;
    if (cmp < 0) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  return false;
}

bool loadState(const std::string& expectIsoDate, GameState& state) {
  const auto lines = readLines(STATE_FILE);
  if (lines.empty() || lines[0] != expectIsoDate) {
    return false;  // no state, or stale state from a previous day's word
  }
  state.isoDate = lines[0];
  state.guesses.clear();
  state.current.clear();
  for (size_t i = 1; i < lines.size(); i++) {
    const std::string w = cleanWord(lines[i], WORD_LEN);
    if (w.empty()) continue;
    if (w.size() == WORD_LEN && static_cast<int>(state.guesses.size()) < MAX_GUESSES) {
      state.guesses.push_back(w);
    } else if (w.size() < WORD_LEN) {
      state.current = w;  // partial in-progress guess (always last)
    }
  }
  return true;
}

}  // namespace WordleStore
