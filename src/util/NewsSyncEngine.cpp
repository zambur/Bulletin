#include "NewsSyncEngine.h"

#include <HalStorage.h>
#include <Logging.h>
#include <OpdsParser.h>
#include <OpdsStream.h>

#include "OpdsServerStore.h"
#include "StringUtils.h"
#include "UrlUtils.h"
#include "network/HttpDownloader.h"

namespace {

std::string urlEncode(const std::string& s) {
  std::string out;
  out.reserve(s.size() * 3);
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else {
      char buf[4];
      snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

void report(NewsSyncEngine::StatusCb cb, void* ctx, size_t idx, NewsSyncEngine::FeedStatus st) {
  if (cb) cb(ctx, idx, st);
}

bool syncServer(const OpdsServer& server, const std::vector<NewsFeed>& feeds, NewsSyncEngine::StatusCb cb, void* ctx) {
  using NewsSyncEngine::FeedStatus;

  // Root feed gives us the OpenSearch template used to find each publication.
  OpdsParser rootParser;
  {
    OpdsParserStream stream{rootParser};
    if (!HttpDownloader::fetchUrl(server.url, stream, server.username, server.password)) {
      LOG_ERR("NEWS", "Failed to fetch OPDS root: %s", server.url.c_str());
      return false;
    }
  }
  std::string searchTemplate = rootParser.getSearchTemplate();
  if (searchTemplate.empty()) {
    LOG_ERR("NEWS", "OPDS server has no search template: %s", server.url.c_str());
    return false;
  }

  for (size_t i = 0; i < feeds.size(); i++) {
    const auto& feed = feeds[i];
    report(cb, ctx, i, FeedStatus::Searching);

    std::string searchUrl = searchTemplate;
    const std::string placeholder = "{searchTerms}";
    const size_t pos = searchUrl.find(placeholder);
    if (pos != std::string::npos) {
      searchUrl.replace(pos, placeholder.length(), urlEncode(feed.name));
    }
    const std::string fullSearchUrl =
        (searchUrl.find("http") == 0) ? searchUrl : UrlUtils::buildUrl(server.url, searchUrl);

    OpdsParser parser;
    {
      OpdsParserStream stream{parser};
      if (!HttpDownloader::fetchUrl(fullSearchUrl, stream, server.username, server.password)) {
        report(cb, ctx, i, FeedStatus::Failed);
        continue;
      }
    }

    // Newest matching issue: titles embed ISO dates, so max(title) == newest.
    const OpdsEntry* best = nullptr;
    for (const auto& entry : parser.getEntries()) {
      if (entry.type != OpdsEntryType::BOOK) continue;
      if (entry.title.compare(0, feed.name.size(), feed.name) != 0) continue;
      if (!best || entry.title > best->title) {
        best = &entry;
      }
    }
    if (!best) {
      report(cb, ctx, i, FeedStatus::NoIssues);
      continue;
    }

    const std::string localPath = feed.dirPath + "/" + StringUtils::sanitizeFilename(best->title) + ".epub";
    if (Storage.exists(localPath.c_str())) {
      report(cb, ctx, i, FeedStatus::UpToDate);
      continue;
    }

    report(cb, ctx, i, FeedStatus::Downloading);
    const std::string downloadUrl = UrlUtils::buildUrl(fullSearchUrl, best->href);
    const auto result =
        HttpDownloader::downloadToFile(downloadUrl, localPath, nullptr, nullptr, server.username, server.password);
    if (result == HttpDownloader::OK) {
      report(cb, ctx, i, FeedStatus::Downloaded);
    } else {
      report(cb, ctx, i, FeedStatus::Failed);
      // A partial file would shadow future syncs of the same issue; drop it.
      if (Storage.exists(localPath.c_str())) {
        Storage.remove(localPath.c_str());
      }
    }
  }
  return true;
}

}  // namespace

namespace NewsSyncEngine {

bool run(const std::vector<NewsFeed>& feeds, StatusCb statusCb, void* ctx) {
  const auto& servers = OPDS_STORE.getServers();
  bool anyServerReachable = false;

  for (const auto& server : servers) {
    if (syncServer(server, feeds, statusCb, ctx)) {
      anyServerReachable = true;
    }
  }

  for (const auto& feed : feeds) {
    NewsFeedStore::pruneOldIssues(feed);
  }
  return anyServerReachable;
}

}  // namespace NewsSyncEngine
