# CrossPoint Reader — Code Walkthrough

A guided map of the codebase for self-study. Written against `develop` @ `4b34a576` (1.4.1 + 32 commits).
This file is untracked — it's a personal study aid, not project documentation. Related official docs:
`docs/contributing/architecture.md`, `docs/file-formats.md`, `README.md` (Internals section).

---

## 1. The big picture

CrossPoint is a single statically-linked firmware binary. There is no OS/app split: FreeRTOS
(the scheduler) is compiled in alongside the application. Everything below runs in one address
space on one RISC-V core with ~380 KB of RAM.

The code is organized in strict layers. Calls flow downward only:

```
src/activities/          ← screens (UI logic, one class per screen)
src/components/          ← themes + shared UI widgets (UITheme = "GUI" singleton)
src/                     ← app glue: settings, state, input mapping, stores
lib/Epub, lib/Xtc, ...   ← document engines (parse + layout + cache)
lib/GfxRenderer          ← drawing into the 48 KB framebuffer
lib/EpdFont              ← font data + glyph caches
lib/hal/                 ← HalDisplay / HalGPIO / HalStorage (mutex + logging wrappers)
freeink-sdk/             ← raw hardware drivers (submodule; panel, SD, buttons, battery)
```

**Rule of the house:** application code never touches `freeink-sdk` classes directly — always
the `lib/hal` wrappers. SD access especially: SdFat is not thread-safe, so every file operation
goes through `HalStorage`'s recursive mutex (`lib/hal/HalStorage.cpp:32`).

### The two tasks

Almost everything happens on **two FreeRTOS tasks**:

1. **Main loop task** — Arduino's `loop()` in `src/main.cpp:483`. Polls buttons every ~10 ms,
   runs the current activity's `loop()`, handles sleep/power/screenshots.
2. **Render task** — created in `ActivityManager::begin()` (`src/activities/ActivityManager.cpp:24`),
   8 KB stack. Sleeps until notified, then calls the current activity's `render()`. Section
   building (EPUB layout) also happens on this task, inside `EpubReaderActivity::render()`.

They synchronize via `RenderLock` (a mutex; `src/activities/RenderLock.h`) and task
notifications. Wi-Fi/network adds more tasks (ESP-IDF internals + the web server's handlers).

---

## 2. Boot, sleep, and the main loop — `src/main.cpp`

Read this file first; it's only 609 lines and everything hangs off it.

- **Lines 46–108**: all built-in fonts as global objects (data lives in flash via
  `lib/EpdFont/builtinFonts/*.h`).
- **`setup()` (line 305)**: serial → GPIO → SD (`Storage.begin()`) → settings/state/stores
  (JSON files in `/.crosspoint/`) → wake-reason handling → display + fonts → boot routing.
  The routing at lines 401–459 decides between: splash boot, quick-resume (restores the saved
  framebuffer from `sleep_frame.bin`), silent restart (heap-defrag reboot, flagged via
  `RTC_NOINIT_ATTR` variables at line 115), crash-report screen, recovery mode (UP+POWER),
  home, or straight into the reader.
- **`loop()` (line 483)**: input polling, screenshot combo (POWER+DOWN), auto-sleep timer,
  power-button sleep, then `activityManager.loop()`. Ends with the delay policy: `yield()` when
  an activity requests responsiveness (`skipLoopDelay()`, e.g. web server), `delay(10)` normally,
  `delay(50)` + reduced CPU clock when idle.
- **`enterDeepSleep()` (line 237)**: persists state, optionally saves the framebuffer for
  quick-resume, kills Wi-Fi, and calls `powerManager.startDeepSleep()` — which never returns.
  Wake is a full chip reset back into `setup()`.

## 3. The activity model — `src/activities/`

`Activity.h` is the base: `onEnter()` / `loop()` / `render()` / `onExit()`. Activities are
heap-allocated, live one at a time (plus a back-stack), and are deleted on exit — RAM can't
afford more.

`ActivityManager.cpp` is the state machine. Key mechanics:

- Navigation is **deferred**: `pushActivity()` / `popActivity()` / `replaceActivity()` set a
  `pendingAction` that `loop()` executes after the current activity's `loop()` returns —
  avoiding the "delete this while running" problem (`ActivityManager.cpp:160`).
- `requestUpdate()` notifies the render task; `requestUpdateAndWait()` blocks until the paint
  physically completes (used at boot).
- Results flow back Android-style: `startActivityForResult` → `resultHandler` lambda on pop.

Directory tour:

| Directory | Screens |
|---|---|
| `boot_sleep/` | Splash (`BootActivity`), sleep screen (`SleepActivity`) |
| `home/` | `HomeActivity` (menu + recent-book cover), `FileBrowserActivity`, `RecentBooksActivity`, `CrashActivity` |
| `reader/` | `ReaderActivity` (format dispatcher) → `EpubReaderActivity` / `XtcReaderActivity` / `TxtReaderActivity`, plus chapter/bookmark/footnote/percent/menu sub-screens and `KOReaderSyncActivity` |
| `settings/` | `SettingsActivity` + one activity per setting flow (fonts, buttons, language, OPDS servers, clock, SD firmware update…) |
| `network/` | Wi-Fi picker, AP/STA mode selection, `CrossPointWebServerActivity` (file transfer), `CalibreConnectActivity` |
| `browser/` | `OpdsBookBrowserActivity` (online catalogs) |
| `util/` | Keyboard entry, confirmation dialogs, full-screen messages |

## 4. App-level singletons — `src/`

All persisted as JSON in `/.crosspoint/` on the SD card, via the CRTP base
`lib/Serialization/PersistableStore.h` (which exists to keep ArduinoJson template bloat out of flash):

- `CrossPointSettings` (`SETTINGS`) — every user preference. `settings.json`.
- `CrossPointState` (`APP_STATE`) — runtime state: open book path, sleep context. `state.json`.
- `RecentBooksStore`, `OpdsServerStore`, `WifiCredentialStore`, `KOReaderCredentialStore` —
  credentials are XOR-obfuscated with the chip's MAC (`lib/Serialization/ObfuscationUtils.h`).
- `MappedInputManager` — translates physical buttons → logical buttons (`Button::Confirm`,
  `Button::PageForward`…) honoring user remapping and orientation. Activities never read raw GPIO.
- `components/UITheme` (`GUI`) — theme singleton; all widget drawing (headers, popups, lists,
  battery icon) goes through it. Themes: `themes/BaseTheme` (Classic), `lyra/`, `roundedraff/`.

## 5. The EPUB engine — `lib/Epub/` (the heart, ~34 K lines)

### Opening a book: `Epub.cpp`

`Epub::load()` → find `container.xml` → parse OPF (spine, manifest, metadata) → build or load
`book.bin` (`Epub/BookMetadataCache.cpp`) → TOC from NAV/NCX parsers → collect CSS file list.
Everything parsed once is cached to `/.crosspoint/epub_<hash>/` so reopening skips the XML work.

ZIP access is `lib/ZipFile/ZipFile.cpp` + `lib/InflateReader` (uzlib wrapper): streaming decompress,
never the whole file in RAM. Central-directory lookups are a linear scan memoized by a cursor +
an optional stat cache (`loadFileStatSlim`, `ZipFile.cpp:110`).

### Laying out a chapter: `Section.cpp` + `parsers/ChapterHtmlSlimParser.cpp`

This is the expensive path — first open of a chapter:

1. Inflate the chapter HTML out of the ZIP to `/.crosspoint/epub_<hash>/html/<n>.html`
   (cached independently of render settings, so font changes don't re-inflate).
2. Stream it through expat (`ChapterHtmlSlimParser`), building styled text runs
   (`ParsedText.cpp` — word measurement, kerning, hyphenation via `hyphenation/`, bidi via
   `lib/MiniBidi`), breaking into `Page` objects of positioned `PageLine`/`PageImage` elements.
3. Each completed page is serialized immediately to `sections/<n>.bin` (never all pages in RAM).
4. `commitBuildFile()` writes lookup tables (page offsets, anchors→page, paragraph→page,
   list-item→page), then stamps the version byte **last** as the commit point, then renames
   the tmp file into place — crash-safe by construction (`Section.cpp:506`).

Two clever mechanisms worth reading:

- **Incremental builds**: `startBuild()` / `buildSomeMore(maxPages)` — the reader lays out a few
  pages per render tick so you can start reading immediately; `EpubReaderActivity::loop()`
  continues building in the background (`BACKGROUND_BUILD_PAGES_PER_TICK`).
- **Partial sections**: exiting mid-build suspends to a "partial" .bin (version sentinel
  `0xFE - …`, `Section.cpp:33`) carrying a byte-watermark so the next open resumes and the
  page-count estimator (`estimatedTotalPages()`, an EMA-damped extrapolation) stays sane.

### Reading a page back

`Section::loadPage()` → seek into the LUT → seek to the page blob → `Page::deserialize()`
(`Page.cpp:156`) reconstructs elements field-by-field; `TextBlock` word data arrives as one
flat arena read (format v29). Rendering a page = iterating elements and drawing each.

### Cache invalidation

The section header stores fontId, line spacing, margins-derived viewport, hyphenation,
alignment, etc. (`Section.cpp:110`). Any mismatch → rebuild. `book.bin` and the HTML cache
survive; only layout is redone.

## 6. Rendering — `lib/GfxRenderer/` + `lib/EpdFont/`

- One 48 KB framebuffer (1 bit/pixel, 800×480). `drawPixel` (`GfxRenderer.cpp:326`) does
  orientation rotation + bounds check per pixel; glyphs are blitted pixel-by-pixel
  (`renderCharImpl`, `GfxRenderer.cpp:215`).
- **Grayscale on a mono buffer**: anti-aliased text and images need 2-bit rendering. In
  single-buffer mode there's no second 48 KB to spare, so it renders **band-by-band** into a
  small strip scratch buffer (`_stripActive` redirect in `drawPixel`), with per-glyph band
  culling. See the tiled-grayscale block in `EpubReaderActivity.cpp:1319` and
  `GfxRenderer.cpp:1841`.
- **Refresh discipline** (e-ink ghosting): pages normally use FAST_REFRESH; every N pages
  (user setting) a HALF_REFRESH cleans ghosts (`ReaderUtils::displayWithRefreshCycle`). Image
  pages use a double-FAST trick with the image region blanked first
  (`EpubReaderActivity.cpp:1289`).
- **Fonts**: built-ins live compressed in flash; `FontCacheManager` + `FontDecompressor`
  decompress glyph bitmaps into a RAM cache on demand, with a pre-warm scan pass before each
  page render (`renderContents`, `EpubReaderActivity.cpp:1267`). SD-card fonts
  (`SdCardFont.cpp`) stream glyphs from `.cpfont` files with sorted/sequential reads and an
  instrumented prewarm (`buildAdvanceTable`).
- Panel drivers live in the SDK: `freeink-sdk/libs/display/FreeInkDisplay/src/driver/`
  (`Uc8253X3Driver` = your X3, `Ssd1677Driver` = X4). `EpdBus::waitBusy` polls the BUSY pin
  with `delay(1)` — the render task blocks there during the physical refresh.

## 7. The reader activity — `src/activities/reader/EpubReaderActivity.cpp`

The most complex activity (1649 lines). Mental model:

- `onEnter()`: load `progress.bin` (spine index + page), create `Section`, kick off build/load.
- `loop()`: handle page-turn buttons (with long-press repeat), background `buildSomeMore()`,
  auto page turn, menu/bookmark/footnote entry.
- `render()` (render task): ensure section built to the target page → `loadPage()` →
  `renderContents()` (prewarm scan → BW render → display → optional grayscale band pass) →
  save progress if position changed (`writeAtomic`, `ProgressFile.h`) — a tmp-write + rename
  so progress.bin can never be torn (issue #2275).
- Chapter navigation, go-to-percent, KOReader sync position mapping
  (`lib/KOReaderSync/ProgressMapper.cpp` — XPath ↔ spine/page translation) hang off the menu.

## 8. Networking — `src/network/`

All on-demand; nothing runs in the background while reading.

- `CrossPointWebServer.cpp` (1934 lines): HTTP server (port 80) serving the browser UI from
  `html/*.generated.h` (source HTML in `data/html/`, gzipped into flash at build time), REST
  endpoints (`docs/webserver-endpoints.md`), WebSocket upload server (port 81, 4 KB SD write
  buffering, `CrossPointWebServer.cpp:596`), WebDAV (`WebDAVHandler.cpp`), UDP discovery.
- `HttpDownloader` — shared by OPDS downloads, OTA, and font downloads.
- OTA: `OtaUpdater` (GitHub release check → download to SD) → `FirmwareFlasher`
  (validate ESP image → raw-write inactive partition → `OtaBootSwitch` flips otadata).
- Calibre wireless: `CalibreConnectActivity` speaks Calibre's smart-device protocol.

## 9. Other document formats

- `lib/Xtc/` — Xteink's page-image container format (pre-rendered bitmaps; `XtcParser.cpp`).
- `lib/Txt/` + `TxtReaderActivity` — plain text with on-the-fly pagination.
- BMP viewing via `lib/GfxRenderer/Bitmap.cpp`; PNG/JPEG → BMP converters in
  `lib/PngToBmpConverter` / `lib/JpegToBmpConverter` (used for covers and web-served previews).

## 10. Where to look when you wonder "how does X work?"

| Question | Start here |
|---|---|
| What happens at boot? | `src/main.cpp:305` |
| How does a button press become an action? | `src/MappedInputManager.cpp`, then the activity's `loop()` |
| Why is the first open of a book slow? | `Section::startBuild` (`lib/Epub/Epub/Section.cpp:231`) |
| What's in the SD cache? | `docs/file-formats.md`, `README.md` Internals |
| How does a page turn work? | `EpubReaderActivity::loop()` → `render()` → `Section::loadPage` |
| How is grayscale possible with one buffer? | `EpubReaderActivity.cpp:1319` + `GfxRenderer.cpp:1841` |
| Where do settings get saved? | `CrossPointSettings.cpp` via `PersistableStore` |
| How do translations work? | `docs/i18n.md`, `lib/I18n/translations/*.yaml`, `tr()` macro |
| How does OTA avoid bricking? | `src/network/FirmwareFlasher.h`, `OtaBootSwitch.h`, `partitions.csv` |
| Why a mutex around all SD I/O? | CLAUDE.md "SdFat is not thread-safe", `lib/hal/HalStorage.cpp` |

## 11. Build-time generation (never edit these by hand)

- `src/network/html/*.generated.h` ← `data/html/` via `scripts/build_html.py`
- `lib/I18n/I18nKeys.h|I18nStrings.*` ← `lib/I18n/translations/*.yaml` via `scripts/gen_i18n.py`
- `lib/Epub/Epub/hyphenation/generated/` ← `scripts/generate_hyphenation_trie.py`
- Version string ← `scripts/git_branch.py` (dev builds)

## 12. Tests

`test/` holds PlatformIO unit tests (differential rounding, hyphenation evaluation, UTF-8,
JSON parsers) plus generator scripts for synthetic test EPUBs (`scripts/generate_*_epub.py`).
CI builds every PR (`.github/workflows/ci.yml`) and enforces clang-format 21.
