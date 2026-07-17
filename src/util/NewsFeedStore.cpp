#include "NewsFeedStore.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

#include "BookCacheUtils.h"

namespace {

bool isEpubName(const char* name) {
  const size_t len = strlen(name);
  return len > 5 && strcasecmp(name + len - 5, ".epub") == 0 && name[0] != '.';
}

// Collect .epub filenames in a feed folder, newest (lexicographically greatest) first.
std::vector<std::string> listIssuesNewestFirst(const std::string& dirPath) {
  std::vector<std::string> issues;
  issues.reserve(NewsFeedStore::KEEP_ISSUES + 2);
  HalFile dir = Storage.open(dirPath.c_str());
  if (!dir || !dir.isDirectory()) {
    return issues;
  }
  while (true) {
    HalFile entry = dir.openNextFile();
    if (!entry) break;
    if (entry.isDirectory()) continue;
    char name[128];
    entry.getName(name, sizeof(name));
    if (isEpubName(name)) {
      issues.emplace_back(name);
    }
  }
  std::sort(issues.begin(), issues.end(), std::greater<>());
  return issues;
}

}  // namespace

std::vector<NewsFeed> NewsFeedStore::scanFeeds() {
  std::vector<NewsFeed> feeds;
  HalFile dir = Storage.open(NEWS_DIR);
  if (!dir || !dir.isDirectory()) {
    return feeds;  // no /News directory: no feeds configured
  }
  feeds.reserve(8);
  while (true) {
    HalFile entry = dir.openNextFile();
    if (!entry) break;
    if (!entry.isDirectory()) continue;
    char name[64];
    entry.getName(name, sizeof(name));
    if (name[0] == '.') continue;

    NewsFeed feed;
    feed.name = name;
    feed.dirPath = std::string(NEWS_DIR) + "/" + name;
    const std::string logo = feed.dirPath + "/logo.bmp";
    if (Storage.exists(logo.c_str())) {
      feed.logoPath = logo;
    }
    auto issues = listIssuesNewestFirst(feed.dirPath);
    if (!issues.empty()) {
      feed.newestIssue = std::move(issues.front());
    }
    feeds.push_back(std::move(feed));
  }
  std::sort(feeds.begin(), feeds.end(), [](const NewsFeed& a, const NewsFeed& b) { return a.name < b.name; });
  LOG_DBG("NEWS", "Scanned %d feed folders", static_cast<int>(feeds.size()));
  return feeds;
}

void NewsFeedStore::pruneOldIssues(const NewsFeed& feed) {
  const auto issues = listIssuesNewestFirst(feed.dirPath);
  for (size_t i = KEEP_ISSUES; i < issues.size(); i++) {
    const std::string path = feed.dirPath + "/" + issues[i];
    clearBookCache(path);  // drop the .crosspoint cache dir before the file
    if (Storage.remove(path.c_str())) {
      LOG_INF("NEWS", "Pruned old issue %s", path.c_str());
    } else {
      LOG_ERR("NEWS", "Failed to prune %s", path.c_str());
    }
  }
}
