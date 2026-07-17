#include "WordleFetch.h"

#include <HalClock.h>
#include <Logging.h>

#include <cstdio>
#include <ctime>

#include "CrossPointSettings.h"
#include "WordleStore.h"
#include "network/HttpDownloader.h"

namespace WordleFetch {

bool fetchToday() {
  // NTP gives us the current UTC time; the daily word is keyed to the LOCAL
  // date (NYT rolls the puzzle at local midnight), so apply the user's clock
  // UTC offset (Settings -> Clock offset, quarter-hour steps biased by 48 —
  // same math as HalClock::formatTime).
  if (!halClock.syncFromNTP()) {
    LOG_ERR("WRDL", "NTP sync failed");
    return false;
  }
  uint8_t offsetBiased = SETTINGS.clockUtcOffsetQ;
  if (offsetBiased > 104) offsetBiased = 104;
  const int offsetSeconds = (static_cast<int>(offsetBiased) - 48) * 15 * 60;
  const time_t localNow = time(nullptr) + offsetSeconds;
  struct tm localTm;
  gmtime_r(&localNow, &localTm);  // gmtime on the shifted epoch = local calendar date
  char date[11];
  strftime(date, sizeof(date), "%Y-%m-%d", &localTm);

  char url[96];
  snprintf(url, sizeof(url), "https://www.nytimes.com/svc/wordle/v2/%s.json", date);
  LOG_INF("WRDL", "Fetching %s", url);

  std::string body;
  if (!HttpDownloader::fetchUrl(url, body, "", "")) {
    LOG_ERR("WRDL", "Word fetch failed");
    return false;
  }

  // Extract "solution":"xxxxx" without pulling a JSON parser into this TU.
  const std::string key = "\"solution\":\"";
  const size_t p = body.find(key);
  std::string sol;
  if (p != std::string::npos) {
    const size_t start = p + key.size();
    const size_t end = body.find('"', start);
    if (end != std::string::npos) sol = body.substr(start, end - start);
  }
  if (sol.size() != WordleStore::WORD_LEN) {
    LOG_ERR("WRDL", "Bad solution parse (len %d)", static_cast<int>(sol.size()));
    return false;
  }

  return WordleStore::saveWord(date, sol);
}

}  // namespace WordleFetch
