#pragma once

#include <string>
#include <vector>

// A publication folder under /News on the SD card. The folder name is the
// publication name and must match the title prefix of its OPDS entries
// (e.g. folder "The Verge" <-> catalog title "The Verge — 2026-07-12").
struct NewsFeed {
  std::string name;         // folder name == publication name
  std::string dirPath;      // /News/<name>
  std::string logoPath;     // <dirPath>/logo.bmp, empty if absent
  std::string newestIssue;  // newest .epub filename in the folder, empty if none
};

namespace NewsFeedStore {

constexpr char NEWS_DIR[] = "/News";
constexpr int KEEP_ISSUES = 2;  // newest issues retained per feed by prune

// Scan /News for publication folders, sorted by name. Issues sort by filename;
// the daily EPUBs embed ISO dates, so lexicographic max == newest.
std::vector<NewsFeed> scanFeeds();

// Delete all but the newest KEEP_ISSUES epubs in the feed folder, including
// each deleted issue's .crosspoint reading cache.
void pruneOldIssues(const NewsFeed& feed);

}  // namespace NewsFeedStore
