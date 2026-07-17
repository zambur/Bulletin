#include "HomeActivity.h"

#include <Bitmap.h>
#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Utf8.h>
#include <Xtc.h>

#include <cstring>
#include <vector>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "NewsSyncActivity.h"
#include "WordleGameActivity.h"
#include "WordleSyncActivity.h"
#include "OpdsServerStore.h"
#include "util/WordleStore.h"
#include "RecentBooksStore.h"
#include "components/UITheme.h"
#include "fontIds.h"

int HomeActivity::getMenuItemCount() const {
  switch (currentPage) {
    case PAGE_NEWS:
      return static_cast<int>(newsFeeds.size());  // sync is on the Back button, not a row
    case PAGE_WORDLE:
      return 0;  // no list: Confirm = Play, Back = Sync
    case PAGE_TOOLS:
      return 3;  // File Transfer, OPDS Browser, Settings
    default: {
      int count = 2;  // File Browser, Recents
      if (!recentBooks.empty()) {
        count += recentBooks.size();
      }
      return count;
    }
  }
}

void HomeActivity::loadRecentBooks(int maxBooks) {
  recentBooks.clear();
  const auto& books = RECENT_BOOKS.getBooks();
  recentBooks.reserve(std::min(static_cast<int>(books.size()), maxBooks));

  const std::string newsPrefix = std::string(NewsFeedStore::NEWS_DIR) + "/";
  for (const RecentBook& book : books) {
    // Limit to maximum number of recent books
    if (recentBooks.size() >= maxBooks) {
      break;
    }

    // News digests live on the news page, not in the reading strip. (New ones
    // are no longer added to the store; this also hides pre-existing entries.)
    if (book.path.compare(0, newsPrefix.size(), newsPrefix) == 0) {
      continue;
    }

    // Skip if file no longer exists
    if (RecentBooksStore::isMissing(book)) {
      continue;
    }

    recentBooks.push_back(book);
  }
}

void HomeActivity::loadRecentCovers(int coverHeight) {
  recentsLoading = true;
  bool showingLoading = false;
  Rect popupRect;

  int progress = 0;
  for (RecentBook& book : recentBooks) {
    if (!book.coverBmpPath.empty()) {
      std::string coverPath = UITheme::getCoverThumbPath(book.coverBmpPath, coverHeight);
      if (!Storage.exists(coverPath.c_str())) {
        // If epub, try to load the metadata for title/author and cover
        if (FsHelpers::hasEpubExtension(book.path)) {
          Epub epub(book.path, "/.crosspoint");
          // Skip loading css since we only need metadata here
          epub.load(false, true);

          // Try to generate thumbnail image for Continue Reading card
          if (!showingLoading) {
            showingLoading = true;
            popupRect = GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
          }
          GUI.fillPopupProgress(renderer, popupRect, 10 + progress * (90 / recentBooks.size()));
          bool success = epub.generateThumbBmp(coverHeight);
          if (!success) {
            RECENT_BOOKS.updateBook(book.path, book.title, book.author, "");
            book.coverBmpPath = "";
          }
          coverRendered = false;
          requestUpdate();
        } else if (FsHelpers::hasXtcExtension(book.path)) {
          // Handle XTC file
          Xtc xtc(book.path, "/.crosspoint");
          if (xtc.load()) {
            // Try to generate thumbnail image for Continue Reading card
            if (!showingLoading) {
              showingLoading = true;
              popupRect = GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
            }
            GUI.fillPopupProgress(renderer, popupRect, 10 + progress * (90 / recentBooks.size()));
            bool success = xtc.generateThumbBmp(coverHeight);
            if (!success) {
              RECENT_BOOKS.updateBook(book.path, book.title, book.author, "");
              book.coverBmpPath = "";
            }
            coverRendered = false;
            requestUpdate();
          }
        }
      }
    }
    progress++;
  }

  recentsLoaded = true;
  recentsLoading = false;
}

void HomeActivity::onEnter() {
  Activity::onEnter();

  hasOpdsServers = OPDS_STORE.hasServers();

  const auto& metrics = UITheme::getInstance().getMetrics();
  loadRecentBooks(metrics.homeRecentBooksCount);

  if (initialMenuItem == HomeMenuItem::NEWS_PAGE) {
    // Backing out of a news digest returns to the news page.
    currentPage = PAGE_NEWS;
    selectorIndex = 0;
  } else if (initialMenuItem == HomeMenuItem::WORDLE_PAGE) {
    // Post-sync silent restart lands back on the wordle page.
    currentPage = PAGE_WORDLE;
    selectorIndex = 0;
  } else
      // Tools-page items land on the tools page (e.g. returning from those activities).
      if (initialMenuItem == HomeMenuItem::FILE_TRANSFER || initialMenuItem == HomeMenuItem::OPDS_BROWSER ||
          initialMenuItem == HomeMenuItem::SETTINGS_MENU) {
    currentPage = PAGE_TOOLS;
    selectorIndex = initialMenuItem == HomeMenuItem::FILE_TRANSFER ? TOOLS_FILE_TRANSFER
                    : initialMenuItem == HomeMenuItem::OPDS_BROWSER ? TOOLS_OPDS
                                                                    : TOOLS_SETTINGS;
  } else if (initialMenuItem == HomeMenuItem::NONE) {
    // Plain boot/wake: land on the page that was current at sleep, so a
    // quick-resume first paint matches the restored panel content.
    currentPage = std::min<int>(APP_STATE.homeCurrentPage, PAGE_COUNT - 1);
    if (currentPage == PAGE_NEWS) newsFeedsScanned = false;
    selectorIndex = 0;
  } else {
    const auto base = static_cast<int>(recentBooks.size());
    selectorIndex = base + menuItemToIndex(initialMenuItem);
  }
  APP_STATE.homeCurrentPage = static_cast<uint8_t>(currentPage);

  // Trigger first update
  requestUpdate();
}

void HomeActivity::onExit() {
  Activity::onExit();

  // Free the stored cover buffer if any
  freeCoverBuffer();
}

bool HomeActivity::storeCoverBuffer() {
  // render() must have already set the cover rect; without it we'd be back to
  // cloning the whole framebuffer.
  if (coverRectW <= 0 || coverRectH <= 0) return false;
  freeCoverBuffer();
  const size_t needed = renderer.getRegionByteSize(coverRectX, coverRectY, coverRectW, coverRectH);
  if (needed == 0) return false;
  coverBuffer = static_cast<uint8_t*>(malloc(needed));
  if (!coverBuffer) {
    LOG_ERR("HOME", "OOM: cover buffer (%u bytes)", (unsigned)needed);
    return false;
  }
  coverBufferSize = needed;
  if (!renderer.copyRegionToBuffer(coverRectX, coverRectY, coverRectW, coverRectH, coverBuffer, coverBufferSize)) {
    free(coverBuffer);
    coverBuffer = nullptr;
    coverBufferSize = 0;
    return false;
  }
  return true;
}

bool HomeActivity::restoreCoverBuffer() {
  if (!coverBuffer || coverRectW <= 0 || coverRectH <= 0) return false;
  return renderer.copyBufferToRegion(coverRectX, coverRectY, coverRectW, coverRectH, coverBuffer, coverBufferSize);
}

void HomeActivity::freeCoverBuffer() {
  if (coverBuffer) {
    free(coverBuffer);
    coverBuffer = nullptr;
  }
  coverBufferSize = 0;
  coverBufferStored = false;
}

void HomeActivity::loop() {
  // Side buttons flip between home pages (iPhone-style). They are deliberately
  // NOT part of list navigation here, unlike every other list screen: front
  // buttons own the in-page selection. No wrap-around, matching the metaphor.
  if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    if (currentPage < PAGE_COUNT - 1) {
      currentPage++;
      selectorIndex = 0;
      if (currentPage == PAGE_NEWS) newsFeedsScanned = false;  // issues may have changed
      // RAM only; persisted by the save-at-sleep so wake restores this page.
      APP_STATE.homeCurrentPage = static_cast<uint8_t>(currentPage);
      requestUpdate();
    }
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
    if (currentPage > 0) {
      currentPage--;
      selectorIndex = 0;
      if (currentPage == PAGE_NEWS) newsFeedsScanned = false;  // issues may have changed
      APP_STATE.homeCurrentPage = static_cast<uint8_t>(currentPage);
      requestUpdate();
    }
    return;
  }

  // News page: Back triggers a sync (Back is otherwise unused on Home).
  if (currentPage == PAGE_NEWS && !newsFeeds.empty() &&
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    // Rescan when we come back: the sync may have added issues.
    newsFeedsScanned = false;
    startActivityForResult(std::make_unique<NewsSyncActivity>(renderer, mappedInput),
                           [this](const ActivityResult&) { requestUpdate(); });
    return;
  }

  // Wordle page: Back fetches the day's word.
  if (currentPage == PAGE_WORDLE && mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    startActivityForResult(std::make_unique<WordleSyncActivity>(renderer, mappedInput),
                           [this](const ActivityResult&) { requestUpdate(); });
    return;
  }

  const int menuCount = getMenuItemCount();

  // Front buttons only (Right/Left), not the NavNext/NavPrevious composites,
  // which would also consume the side buttons repurposed for paging above.
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Right}, [this, menuCount] {
    selectorIndex = ButtonNavigator::nextIndex(selectorIndex, menuCount);
    requestUpdate();
  });

  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Left}, [this, menuCount] {
    selectorIndex = ButtonNavigator::previousIndex(selectorIndex, menuCount);
    requestUpdate();
  });

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (currentPage == PAGE_NEWS) {
      if (selectorIndex >= 0 && selectorIndex < static_cast<int>(newsFeeds.size())) {
        const auto& feed = newsFeeds[selectorIndex];
        if (!feed.newestIssue.empty()) {
          // Open on the chapter list: for a news digest that IS the article list.
          activityManager.goToReader(feed.dirPath + "/" + feed.newestIssue, /*openChapterList=*/true);
        }
        // Feeds without issues are grayed out: Confirm is a no-op.
      }
    } else if (currentPage == PAGE_WORDLE) {
      // Play launches the game (reads the cached word; prompts to sync if none).
      startActivityForResult(std::make_unique<WordleGameActivity>(renderer, mappedInput),
                             [this](const ActivityResult&) { requestUpdate(); });
    } else if (currentPage == PAGE_TOOLS) {
      switch (selectorIndex) {
        case TOOLS_FILE_TRANSFER:
          onFileTransferOpen();
          break;
        case TOOLS_OPDS:
          // With no servers configured this still opens the server list
          // activity, which is where the user can add one.
          onOpdsBrowserOpen();
          break;
        case TOOLS_SETTINGS:
          onSettingsOpen();
          break;
        default:
          break;
      }
    } else if (selectorIndex < recentBooks.size()) {
      onSelectBook(recentBooks[selectorIndex].path);
    } else {
      const int menuIndex = selectorIndex - static_cast<int>(recentBooks.size());
      switch (indexToMenuItem(menuIndex)) {
        case HomeMenuItem::FILE_BROWSER:
          onFileBrowserOpen();
          break;
        case HomeMenuItem::RECENTS:
          onRecentsOpen();
          break;
        default:
          break;
      }
    }
  }
}

void HomeActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  renderer.clearScreen();

  if (currentPage == PAGE_NEWS) {
    renderNewsPage(pageWidth, pageHeight);
  } else if (currentPage == PAGE_WORDLE) {
    renderWordlePage(pageWidth, pageHeight);
  } else if (currentPage == PAGE_TOOLS) {
    renderToolsPage(pageWidth, pageHeight);
  } else {
    renderMainPage(pageWidth, pageHeight);
  }

  drawPageIndicator(pageWidth, pageHeight);
  renderer.displayBuffer();

  if (!firstRenderDone) {
    firstRenderDone = true;
    requestUpdate();
  } else if (!recentsLoaded && !recentsLoading) {
    recentsLoading = true;
    loadRecentCovers(metrics.homeCoverHeight);
  }
}

int HomeActivity::drawPageHeading(GfxRenderer& renderer, const char* title, const int pageWidth) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int bandTop = metrics.topPadding;
  const int bandHeight = metrics.headerHeight;

  // Battery at the right edge, matching the themed header's placement. The
  // screen is already cleared in render(), so no pre-clear fill is needed.
  const int batteryX = pageWidth - 12 - metrics.batteryWidth;
  const bool showPct =
      SETTINGS.hideBatteryPercentage != CrossPointSettings::HIDE_BATTERY_PERCENTAGE::HIDE_ALWAYS;
  GUI.drawBatteryRight(renderer, Rect{batteryX, bandTop + 5, metrics.batteryWidth, metrics.batteryHeight}, showPct);

  // Centered title, slightly larger than the themed header's UI_12. No line.
  const int titleFont = NOTOSANS_16_FONT_ID;
  const int titleTop = bandTop + (bandHeight - renderer.getTextHeight(titleFont)) / 2;
  renderer.drawCenteredText(titleFont, titleTop, title, true, EpdFontFamily::BOLD);

  return bandTop + bandHeight;  // y just below the heading band
}

void HomeActivity::renderMainPage(const int pageWidth, const int pageHeight) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  bool bufferRestored = coverBufferStored && restoreCoverBuffer();

  // Start all content below the heading band so the title isn't overlapped.
  const int contentTop = drawPageHeading(renderer, tr(STR_READING), pageWidth) + metrics.verticalSpacing;

  // Record the tile rect so storeCoverBuffer (called from the theme) knows
  // which sub-region of the framebuffer to snapshot. ~16 KB in Portrait
  // instead of the 48 KB full framebuffer the previous bind captured.
  coverRectX = 0;
  coverRectY = contentTop;
  coverRectW = pageWidth;
  coverRectH = metrics.homeCoverTileHeight;

  GUI.drawRecentBookCover(renderer, Rect{0, contentTop, pageWidth, metrics.homeCoverTileHeight}, recentBooks,
                          selectorIndex, coverRendered, coverBufferStored, bufferRestored,
                          std::bind(&HomeActivity::storeCoverBuffer, this));

  // Build menu items dynamically. Transfer/OPDS/Settings live on the tools page.
  std::vector<const char*> menuItems = {tr(STR_BROWSE_FILES), tr(STR_MENU_RECENT_BOOKS)};
  std::vector<UIIcon> menuIcons = {Folder, Recent};

  if (metrics.homeContinueReadingInMenu && !recentBooks.empty()) {
    // Insert Continue Reading at the top if enabled in theme
    menuItems.insert(menuItems.begin(), tr(STR_CONTINUE_READING));
    menuIcons.insert(menuIcons.begin(), Book);
  }

  const int menuTop = contentTop + metrics.homeCoverTileHeight + metrics.homeMenuTopOffset;
  GUI.drawButtonMenu(
      renderer,
      Rect{0, menuTop, pageWidth, pageHeight - menuTop - metrics.buttonHintsHeight - metrics.verticalSpacing},
      static_cast<int>(menuItems.size()),
      metrics.homeContinueReadingInMenu ? selectorIndex : selectorIndex - recentBooks.size(),
      [&menuItems](int index) { return std::string(menuItems[index]); },
      [&menuIcons](int index) { return menuIcons[index]; });

  const auto labels = mappedInput.mapLabels("", tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void HomeActivity::renderNewsPage(const int pageWidth, const int pageHeight) {
  const auto& metrics = UITheme::getInstance().getMetrics();

  if (!newsFeedsScanned) {
    newsFeeds = NewsFeedStore::scanFeeds();
    newsFeedsScanned = true;
    if (!pendingNewsSelection.empty()) {
      // Returning from a digest: land the selection on that feed's row.
      for (size_t i = 0; i < newsFeeds.size(); i++) {
        if (newsFeeds[i].name == pendingNewsSelection) {
          selectorIndex = static_cast<int>(i);
          break;
        }
      }
      pendingNewsSelection.clear();
    }
    if (selectorIndex >= getMenuItemCount()) selectorIndex = 0;
  }

  drawPageHeading(renderer, tr(STR_NEWS), pageWidth);

  if (newsFeeds.empty()) {
    renderer.drawCenteredText(UI_10_FONT_ID, pageHeight / 2, tr(STR_NO_NEWS_FEEDS), true);
    const auto labels = mappedInput.mapLabels("", "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    return;
  }

  // Half the height of the main page's book-cover tile, per design.
  const int rowHeight = metrics.homeCoverTileHeight / 2;
  const int rowGap = 6;
  const int sidePad = metrics.contentSidePadding;
  int y = metrics.topPadding + metrics.headerHeight + metrics.homeMenuTopOffset;

  // Feed rows: logo (left) + name; feeds without a downloaded issue are dimmed.
  const int logoSize = rowHeight - 8;
  for (size_t i = 0; i < newsFeeds.size(); i++) {
    const auto& feed = newsFeeds[i];
    const bool selected = (selectorIndex == static_cast<int>(i));
    const bool hasIssue = !feed.newestIssue.empty();

    if (!hasIssue) {
      // "Grayed out": stipple the row background first (the fill overwrites
      // every pixel), then draw content over it so the row reads as inactive.
      renderer.fillRectDither(sidePad + 2, y + 2, pageWidth - 2 * sidePad - 4, rowHeight - 4, Color::LightGray);
    }
    if (selected) {
      renderer.drawRoundedRect(sidePad, y, pageWidth - 2 * sidePad, rowHeight, 2, 8, true);
    }

    int textX = sidePad + 16;
    if (!feed.logoPath.empty()) {
      HalFile logoFile;
      if (Storage.openFileForRead("NEWS", feed.logoPath, logoFile)) {
        Bitmap logo(logoFile);
        if (logo.parseHeaders() == BmpReaderError::Ok) {
          renderer.drawBitmap(logo, sidePad + 8, y + 4, logoSize, logoSize);
          textX = sidePad + 8 + logoSize + 12;
        }
      }
    }

    // Large title, vertically centered in the row. NOTOSANS_18 is the largest
    // built-in font. drawText()'s y is the TOP of the text (it adds the ascender
    // internally), so center the cap-height block by insetting half the slack.
    const int titleFont = NOTOSANS_18_FONT_ID;
    const int titleHeight = renderer.getTextHeight(titleFont);
    const int titleTop = y + (rowHeight - titleHeight) / 2;
    renderer.drawText(titleFont, textX, titleTop, feed.name.c_str(), true,
                      hasIssue ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
    y += rowHeight + rowGap;
  }

  // Back = Sync on this page only; Confirm/Left/Right as everywhere else.
  const auto labels = mappedInput.mapLabels(tr(STR_SYNC), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void HomeActivity::renderWordlePage(const int pageWidth, const int pageHeight) {
  drawPageHeading(renderer, tr(STR_WORDLE), pageWidth);

  std::string date, solution;
  if (!WordleStore::loadWord(date, solution)) {
    renderer.drawCenteredText(UI_12_FONT_ID, pageHeight / 2, tr(STR_WORDLE_NO_WORD), true);
    const auto labels = mappedInput.mapLabels(tr(STR_SYNC), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    return;
  }

  // Board preview at the game's exact geometry so pressing Play doesn't shift
  // anything on screen — the keyboard simply appears below.
  WordleStore::GameState saved;
  if (!WordleStore::loadState(date, saved)) {
    saved = {};  // fresh board
  }
  WordleGameActivity::drawBoardStandard(renderer, pageWidth, saved.guesses, saved.current, solution);

  const auto labels = mappedInput.mapLabels(tr(STR_SYNC), tr(STR_WORDLE_PLAY), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void HomeActivity::renderToolsPage(const int pageWidth, const int pageHeight) {
  const auto& metrics = UITheme::getInstance().getMetrics();

  // Menu sits directly under the heading (no cover tile on this page).
  const int menuTop = drawPageHeading(renderer, tr(STR_SETTINGS_TITLE), pageWidth) + metrics.verticalSpacing;

  std::vector<const char*> menuItems = {tr(STR_FILE_TRANSFER), tr(STR_OPDS_BROWSER), tr(STR_SETTINGS_TITLE)};
  std::vector<UIIcon> menuIcons = {Transfer, Library, Settings};
  GUI.drawButtonMenu(
      renderer,
      Rect{0, menuTop, pageWidth, pageHeight - menuTop - metrics.buttonHintsHeight - metrics.verticalSpacing},
      static_cast<int>(menuItems.size()), selectorIndex,
      [&menuItems](int index) { return std::string(menuItems[index]); },
      [&menuIcons](int index) { return menuIcons[index]; });

  const auto labels = mappedInput.mapLabels("", tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

// iPhone-style page dots, centered just above the button hints. Drawn by the
// activity (not the theme) so the paging test works identically in all themes.
void HomeActivity::drawPageIndicator(const int pageWidth, const int pageHeight) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  constexpr int DOT_SIZE = 8;
  constexpr int DOT_SPACING = 8;
  constexpr int totalWidth = PAGE_COUNT * DOT_SIZE + (PAGE_COUNT - 1) * DOT_SPACING;
  const int x0 = (pageWidth - totalWidth) / 2;
  const int y = pageHeight - metrics.buttonHintsHeight - DOT_SIZE - 4;

  for (int i = 0; i < PAGE_COUNT; i++) {
    const int x = x0 + i * (DOT_SIZE + DOT_SPACING);
    if (i == currentPage) {
      // lineWidth of half the box fills the rounded rect: a solid dot
      renderer.drawRoundedRect(x, y, DOT_SIZE, DOT_SIZE, DOT_SIZE / 2, DOT_SIZE / 2, true);
    } else {
      renderer.drawRoundedRect(x, y, DOT_SIZE, DOT_SIZE, 1, DOT_SIZE / 2, true);
    }
  }
}

void HomeActivity::onSelectBook(const std::string& path) { activityManager.goToReader(path); }

void HomeActivity::onFileBrowserOpen() { activityManager.goToFileBrowser(); }

void HomeActivity::onRecentsOpen() { activityManager.goToRecentBooks(); }

void HomeActivity::onSettingsOpen() { activityManager.goToSettings(); }

void HomeActivity::onFileTransferOpen() { activityManager.goToFileTransfer(); }

void HomeActivity::onOpdsBrowserOpen() { activityManager.goToBrowser(); }
