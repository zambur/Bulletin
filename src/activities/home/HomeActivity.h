#pragma once
#include <functional>
#include <vector>

#include "./FileBrowserActivity.h"
#include "activities/Activity.h"
#include "util/ButtonNavigator.h"
#include "util/NewsFeedStore.h"

struct RecentBook;
struct Rect;

class HomeActivity final : public Activity {
  // Home is paged (iPhone-style): side buttons flip pages, front buttons
  // navigate within the current page.
  // Page 0 = reading, 1 = news feeds, 2 = wordle, 3 = tools/settings.
  static constexpr int PAGE_COUNT = 4;
  static constexpr int PAGE_MAIN = 0;
  static constexpr int PAGE_NEWS = 1;
  static constexpr int PAGE_WORDLE = 2;
  static constexpr int PAGE_TOOLS = 3;

  ButtonNavigator buttonNavigator;
  int currentPage = PAGE_MAIN;
  int selectorIndex = 0;
  bool recentsLoading = false;
  bool recentsLoaded = false;
  bool firstRenderDone = false;
  bool hasOpdsServers = false;
  bool coverRendered = false;      // Track if cover has been rendered once
  bool coverBufferStored = false;  // Track if cover buffer is stored
  uint8_t* coverBuffer = nullptr;  // HomeActivity's own buffer for cover image
  size_t coverBufferSize = 0;      // Bytes allocated to coverBuffer
  // Logical rect last passed to drawRecentBookCover. The cover snapshot only
  // needs to cover this region, not the entire framebuffer, so we cache the
  // tile instead of all 48 KB. Set in render() before the call.
  int coverRectX = 0;
  int coverRectY = 0;
  int coverRectW = 0;
  int coverRectH = 0;
  std::vector<RecentBook> recentBooks;
  std::vector<NewsFeed> newsFeeds;
  bool newsFeedsScanned = false;
  // Feed row to preselect after the next news-page scan (set when returning
  // from a digest so the selection lands where the user left off).
  std::string pendingNewsSelection;
  const HomeMenuItem initialMenuItem;

  // Convert HomeMenuItem to menu index on the main (reading) page. Tools-page
  // items (transfer/OPDS/settings) never map to a main-page index.
  static int menuItemToIndex(HomeMenuItem item) {
    int i = 0;
    if (item == HomeMenuItem::FILE_BROWSER) return i;
    ++i;
    if (item == HomeMenuItem::RECENTS) return i;
    return 0;
  }

  // Convert main-page menu index to HomeMenuItem (used in loop)
  static HomeMenuItem indexToMenuItem(int idx) {
    int i = 0;
    if (idx == i++) return HomeMenuItem::FILE_BROWSER;
    if (idx == i) return HomeMenuItem::RECENTS;
    return HomeMenuItem::NONE;
  }

  // Tools page rows, in display order
  static constexpr int TOOLS_FILE_TRANSFER = 0;
  static constexpr int TOOLS_OPDS = 1;
  static constexpr int TOOLS_SETTINGS = 2;
  void onSelectBook(const std::string& path);
  void onFileBrowserOpen();
  void onRecentsOpen();
  void onSettingsOpen();
  void onFileTransferOpen();
  void onOpdsBrowserOpen();

  int getMenuItemCount() const;
  void renderMainPage(int pageWidth, int pageHeight);
  void renderNewsPage(int pageWidth, int pageHeight);
  void renderWordlePage(int pageWidth, int pageHeight);
  void renderToolsPage(int pageWidth, int pageHeight);
  void drawPageIndicator(int pageWidth, int pageHeight) const;
  bool storeCoverBuffer();    // Store frame buffer for cover image
  bool restoreCoverBuffer();  // Restore frame buffer from stored cover
  void freeCoverBuffer();     // Free the stored cover buffer
  void loadRecentBooks(int maxBooks);
  void loadRecentCovers(int coverHeight);

 public:
  // Per-page banner heading: a centered title (larger than the themed header)
  // plus the battery icon, with no separator line. Static so full-screen
  // sub-activities (e.g. the Wordle game) can draw the identical heading.
  // Returns the y just below the heading band.
  static int drawPageHeading(GfxRenderer& renderer, const char* title, int pageWidth);

  explicit HomeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                        HomeMenuItem initialMenuItemValue = HomeMenuItem::NONE, std::string newsFeedName = {})
      : Activity("Home", renderer, mappedInput),
        pendingNewsSelection(std::move(newsFeedName)),
        initialMenuItem(initialMenuItemValue) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};
