#pragma once

#include <cstddef>
#include <vector>

#include "NewsFeedStore.h"

// The news sync engine, extracted from NewsSyncActivity so the headless
// auto-sync (timer wake) can run the identical logic without any UI. For every
// saved OPDS server: fetch the root feed's OpenSearch template, search each
// /News publication by folder name, download the newest issue not yet on the
// SD card, then prune old issues. WiFi must already be connected.
namespace NewsSyncEngine {

enum class FeedStatus : uint8_t { Searching, Downloading, Downloaded, UpToDate, NoIssues, Failed };

// Progress callback (nullable): fired as each feed advances. Plain function
// pointer + context per the project's no-std::function rule.
using StatusCb = void (*)(void* ctx, size_t feedIndex, FeedStatus status);

// Returns true if at least one OPDS server was reachable.
bool run(const std::vector<NewsFeed>& feeds, StatusCb statusCb, void* ctx);

}  // namespace NewsSyncEngine
