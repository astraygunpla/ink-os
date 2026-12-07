#include <Bitmap.h>
#include <BoardConfig.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Memory.h>
#include <TrustedTime.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <ctime>
#include <utility>

#include "CrossPointSettings.h"
#include "HomeActivity.h"
#include "InkOsVersion.h"
#include "activities/productivity/ProductivityActivities.h"
#include "activities/productivity/ProductivityStorage.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/BookProgress.h"

namespace {
using Button = MappedInputManager::Button;

enum class Dock { Recents, Progress, Apps, Transfer, Settings };
enum class App { Calendar, Habits, Pomodoro, Library, Files, Online };

constexpr int DOCK_COUNT = 5;
constexpr int APP_COUNT = 5;
constexpr int APP_COLUMNS = 3;
constexpr int CAROUSEL_COUNT = 3;
constexpr int THUMB_HEIGHT = 320;

const char* dockLabel(Dock tile) {
  switch (tile) {
    case Dock::Recents:
      return tr(STR_INKOS_HOME_RECENT);
    case Dock::Progress:
      return tr(STR_INKOS_HOME_PROGRESS);
    case Dock::Apps:
      return tr(STR_INKOS_HOME_APPS);
    case Dock::Transfer:
      return tr(STR_INKOS_HOME_TRANSFER);
    case Dock::Settings:
      return tr(STR_INKOS_HOME_SETTINGS);
  }
  return "";
}

void icon(const GfxRenderer& renderer, Dock tile, int x, int y, bool ink) {
  const auto line = [&](int x1, int y1, int x2, int y2) { renderer.drawLine(x + x1, y + y1, x + x2, y + y2, 2, ink); };
  switch (tile) {
    case Dock::Recents:
      renderer.drawRect(x - 12, y - 15, 24, 30, 2, ink);
      line(-11, 8, 10, 8);
      line(-3, -14, -3, -1);
      line(-3, -1, 1, -4);
      line(1, -4, 5, -1);
      line(5, -1, 5, -14);
      break;
    case Dock::Progress:
      line(-14, -14, -14, 14);
      line(-14, 14, 14, 14);
      renderer.fillRect(x - 9, y + 3, 5, 7, ink);
      renderer.fillRect(x - 1, y - 3, 5, 13, ink);
      renderer.fillRect(x + 7, y - 11, 5, 21, ink);
      break;
    case Dock::Apps:
      for (int dx : {-13, 2}) {
        for (int dy : {-13, 2}) renderer.drawRoundedRect(x + dx, y + dy, 11, 11, 2, 2, ink);
      }
      break;
    case Dock::Transfer:
      line(-13, -11, 14, 0);
      line(14, 0, -13, 11);
      line(-13, 11, -6, 0);
      line(-6, 0, -13, -11);
      line(-6, 0, 14, 0);
      break;
    case Dock::Settings:
      for (int dy : {-9, 9}) {
        line(-14, dy, 14, dy);
        renderer.fillRect(x + (dy < 0 ? -9 : 4), y + dy - 3, 6, 7, ink);
      }
      break;
  }
}

void centered(const GfxRenderer& renderer, const Rect& rect, int font, const char* label, bool ink = true,
              EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  const auto text = renderer.truncatedText(font, label, rect.width, style);
  const auto width = renderer.getTextWidth(font, text.c_str(), style);
  renderer.drawText(font, rect.x + (rect.width - width) / 2, rect.y + (rect.height - renderer.getLineHeight(font)) / 2,
                    text.c_str(), ink, style);
}

void arrow(const GfxRenderer& renderer, const Rect& rect, int direction) {
  renderer.drawRect(rect.x, rect.y, rect.width, rect.height, 2, true);
  const int x = rect.x + rect.width / 2;
  const int y = rect.y + rect.height / 2;
  renderer.drawLine(x - direction * 4, y - 7, x + direction * 4, y, 2, true);
  renderer.drawLine(x + direction * 4, y, x - direction * 4, y + 7, 2, true);
}

void statusBar(const GfxRenderer& renderer, const Rect& rect, const std::tm* time) {
  renderer.fillRect(rect.x, rect.y, rect.width, rect.height);
  const int y = rect.y + (rect.height - renderer.getLineHeight(UI_12_FONT_ID)) / 2;
  if (time) {
    char date[16];
    char clock[16];
    std::strftime(date, sizeof(date), "%d/%m", time);
    std::strftime(clock, sizeof(clock), "%H:%M", time);
    renderer.drawText(UI_12_FONT_ID, rect.x + 14, y, date, false, EpdFontFamily::BOLD);
    centered(renderer, rect, UI_12_FONT_ID, clock, false, EpdFontFamily::BOLD);
  } else {
    renderer.drawText(UI_12_FONT_ID, rect.x + 14, y, inkos::NAME, false, EpdFontFamily::BOLD);
  }

  const int battery = std::min<int>(100, powerManager.getBatteryPercentage());
  const int iconX = rect.x + rect.width - 40;
  const int iconY = rect.y + (rect.height - 14) / 2;
  if (SETTINGS.hideBatteryPercentage != CrossPointSettings::HIDE_BATTERY_PERCENTAGE::HIDE_ALWAYS) {
    char percent[8];
    snprintf(percent, sizeof(percent), "%d%%", battery);
    const int percentWidth = renderer.getTextWidth(UI_12_FONT_ID, percent, EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, iconX - 10 - percentWidth, y, percent, false, EpdFontFamily::BOLD);
  }
  renderer.drawRect(iconX, iconY, 24, 14, 2, false);
  renderer.fillRect(iconX + 24, iconY + 4, 3, 6, false);
  if (const int fill = 18 * battery / 100; fill > 0) renderer.fillRect(iconX + 3, iconY + 3, fill, 8, false);
}

void cover(const GfxRenderer& renderer, const Rect& rect, const RecentBook* book, bool featured,
           bool coverReady = false) {
  renderer.fillRect(rect.x, rect.y, rect.width, rect.height, false);
  const int border = featured ? 3 : 1;
  renderer.drawRect(rect.x, rect.y, rect.width, rect.height, border, true);
  const int inset = border + 3;
  if (coverReady && book) {
    const auto path = UITheme::getCoverThumbPath(book->coverBmpPath, THUMB_HEIGHT);
    HalFile file;
    if (Storage.exists(path.c_str()) && Storage.openFileForRead("HOME", path, file)) {
      auto bitmap = makeUniqueNoThrow<Bitmap>(file);
      if (bitmap && bitmap->parseHeaders() == BmpReaderError::Ok && bitmap->getWidth() > 0 && bitmap->getHeight() > 0) {
        const int width = rect.width - 2 * inset;
        const int height = rect.height - 2 * inset;
        const float scale = std::min({1.0f, float(width) / bitmap->getWidth(), float(height) / bitmap->getHeight()});
        const int fittedWidth = static_cast<int>((bitmap->getWidth() - 1) * scale) + 1;
        const int fittedHeight = static_cast<int>((bitmap->getHeight() - 1) * scale) + 1;
        if (renderer.drawBitmap(*bitmap, rect.x + (rect.width - fittedWidth) / 2,
                                rect.y + (rect.height - fittedHeight) / 2, width, height))
          return;
      }
    }
  }
  renderer.drawLine(rect.x + inset, rect.y + inset, rect.x + inset, rect.y + rect.height - inset);
  icon(renderer, Dock::Recents, rect.x + rect.width / 2, rect.y + rect.height / 2, true);
  if (book && featured && rect.height > 90) {
    centered(renderer, Rect{rect.x + 9, rect.y + rect.height * 3 / 4, rect.width - 18, 25}, UI_10_FONT_ID,
             book->title.c_str());
  }
}

void progressBar(const GfxRenderer& renderer, const Rect& rect, int progress) {
  if (progress < 0) return;
  char percent[8];
  snprintf(percent, sizeof(percent), "%d%%", progress);
  const int labelWidth = renderer.getTextWidth(UI_10_FONT_ID, percent);
  const int width = rect.width - labelWidth - 10;
  const int y = rect.y + rect.height / 2 - 5;
  renderer.drawRect(rect.x, y, width, 11, 2, true);
  if (const int fill = (width - 4) * progress / 100; fill > 0) renderer.fillRect(rect.x + 2, y + 2, fill, 7);
  renderer.drawText(UI_10_FONT_ID, rect.x + width + 10, rect.y, percent);
}

void appIcon(const GfxRenderer& renderer, App app, int x, int y, bool ink) {
  const auto line = [&](int x1, int y1, int x2, int y2) { renderer.drawLine(x + x1, y + y1, x + x2, y + y2, 2, ink); };
  switch (app) {
    case App::Calendar:
      renderer.drawRoundedRect(x - 15, y - 11, 30, 25, 2, 3, ink);
      line(-15, -3, 15, -3);
      line(-8, -14, -8, -8);
      line(8, -14, 8, -8);
      break;
    case App::Habits:
      for (int dy : {-8, 1, 10}) {
        line(-14, dy, -11, dy + 2);
        line(-11, dy + 2, -7, dy - 2);
        line(-2, dy, 14, dy);
      }
      break;
    case App::Pomodoro:
      renderer.drawRoundedRect(x - 13, y - 10, 26, 26, 2, 12, ink);
      line(-4, -14, 4, -14);
      line(0, -14, 0, -10);
      line(0, 3, 5, -3);
      break;
    case App::Library:
      icon(renderer, Dock::Recents, x, y, ink);
      break;
    case App::Files:
      renderer.drawRoundedRect(x - 15, y - 6, 30, 19, 2, 2, ink);
      line(-12, -7, -12, -12);
      line(-12, -12, -4, -12);
      line(-4, -12, 0, -7);
      break;
    case App::Online:
      icon(renderer, Dock::Transfer, x, y, ink);
      break;
  }
}

const char* appLabel(App app, bool plugins) {
  switch (app) {
    case App::Calendar:
      return tr(STR_PRODUCTIVITY_CALENDAR);
    case App::Habits:
      return tr(STR_PRODUCTIVITY_HABITS);
    case App::Pomodoro:
      return tr(STR_PRODUCTIVITY_POMODORO);
    case App::Library:
      return tr(STR_LIBRARY);
    case App::Files:
      return tr(STR_PRODUCTIVITY_FILES);
    case App::Online:
      return plugins ? tr(STR_PLUGINS) : tr(STR_OPDS_BROWSER);
  }
  return "";
}
}  // namespace

void HomeActivity::enterProductivityHome() {
  loadRecentBooks(RecentBooksStore::MAX_RECENT_BOOKS);
  hasContinueReading = !recentBooks.empty();
  homeUtcOffset = productivity::homeClockOffsetMinutes();
  homeDock = hasContinueReading ? -1 : static_cast<int>(Dock::Apps);
  switch (initialMenuItem) {
    case HomeMenuItem::NONE:
      break;
    case HomeMenuItem::LIBRARY:
    case HomeMenuItem::FILE_BROWSER:
    case HomeMenuItem::OPDS_BROWSER:
      homePanel = ProductivityPanel::Apps;
      homeDock = static_cast<int>(Dock::Apps);
      homePanelRow = static_cast<int>(initialMenuItem == HomeMenuItem::LIBRARY        ? App::Library
                                      : initialMenuItem == HomeMenuItem::FILE_BROWSER ? App::Files
                                      : hasLibrarySlot()                              ? App::Online
                                                                                      : App::Library);
      break;
    case HomeMenuItem::FILE_TRANSFER:
      homeDock = static_cast<int>(Dock::Transfer);
      break;
    case HomeMenuItem::SETTINGS_MENU:
      homeDock = static_cast<int>(Dock::Settings);
      break;
  }
  requestUpdate();
}

void HomeActivity::loopProductivityHome() {
  const auto now = trustedtime::liveClockThisBoot() ? time(nullptr) / 60 : 0;
  if (homePanel == ProductivityPanel::Dashboard && now != lastHomeMinute) {
    lastHomeMinute = now;
    requestUpdate();
  }

  if (mappedInput.wasReleased(Button::Back)) {
    if (homePanel != ProductivityPanel::Dashboard) {
      RenderLock lock;
      homePanel = ProductivityPanel::Dashboard;
      requestUpdate();
    } else if (hasContinueReading) {
      onRecentBookSelected(recentBooks[homeBook].path);
    }
    return;
  }
  if (mappedInput.wasReleased(Button::Confirm)) {
    if (homePanel == ProductivityPanel::Dashboard) {
      if (homeDock < 0) {
        if (hasContinueReading) onRecentBookSelected(recentBooks[homeBook].path);
        return;
      }
      switch (static_cast<Dock>(homeDock)) {
        case Dock::Transfer:
          onFileTransferOpen();
          return;
        case Dock::Settings:
          onSettingsOpen();
          return;
        case Dock::Recents:
        case Dock::Progress:
        case Dock::Apps: {
          RenderLock lock;
          homePanel = homeDock == static_cast<int>(Dock::Recents)    ? ProductivityPanel::Recents
                      : homeDock == static_cast<int>(Dock::Progress) ? ProductivityPanel::Progress
                                                                     : ProductivityPanel::Apps;
          homePanelRow = 0;
          requestUpdate();
          return;
        }
      }
    }

    if (homePanel == ProductivityPanel::Apps) {
      bool opened = true;
      switch (static_cast<App>(homePanelRow)) {
        case App::Calendar:
          opened = openProductivityApp(ProductivityApp::Calendar, renderer, mappedInput);
          break;
        case App::Habits:
          opened = openProductivityApp(ProductivityApp::Habits, renderer, mappedInput);
          break;
        case App::Pomodoro:
          opened = openProductivityApp(ProductivityApp::Pomodoro, renderer, mappedInput);
          break;
        case App::Library:
          onLibraryOpen();
          break;
        case App::Files:
          onFileBrowserOpen();
          break;
        case App::Online:
          hasPlugins ? onPluginsOpen() : onOpdsBrowserOpen();
          break;
      }
      if (!opened) {
        RenderLock lock;
        GUI.drawPopup(renderer, tr(STR_MEMORY_ERROR));
      }
    } else if (homePanelRow < static_cast<int>(recentBooks.size())) {
      onRecentBookSelected(recentBooks[homePanelRow].path);
    }
    return;
  }

  bool navigating = false;
  const auto vertical = [this, &navigating](int direction) {
    navigating = true;
    RenderLock lock;
    switch (homePanel) {
      case ProductivityPanel::Dashboard:
        if (direction < 0 && hasContinueReading)
          homeDock = -1;
        else if (direction > 0 && homeDock < 0)
          homeDock = static_cast<int>(Dock::Apps);
        else
          return;
        break;
      case ProductivityPanel::Apps: {
        if ((direction < 0 && homePanelRow < APP_COLUMNS) || (direction > 0 && homePanelRow >= APP_COLUMNS)) return;
        homePanelRow = std::min(homePanelRow + direction * APP_COLUMNS, APP_COUNT + hasLibrarySlot() - 1);
        break;
      }
      case ProductivityPanel::Recents:
      case ProductivityPanel::Progress: {
        const int count =
            std::min(static_cast<int>(recentBooks.size()),
                     homePanel == ProductivityPanel::Progress ? CAROUSEL_COUNT : RecentBooksStore::MAX_RECENT_BOOKS);
        const int next = std::clamp(homePanelRow + direction, 0, std::max(0, count - 1));
        if (next == homePanelRow) return;
        homePanelRow = next;
        break;
      }
    }
    requestUpdate();
  };
  const auto horizontal = [this, &navigating](int direction) {
    navigating = true;
    RenderLock lock;
    if (homePanel == ProductivityPanel::Apps) {
      const int count = APP_COUNT + hasLibrarySlot();
      homePanelRow = (homePanelRow + direction + count) % count;
      requestUpdate();
      return;
    }
    if (homePanel != ProductivityPanel::Dashboard) return;
    if (homeDock < 0) {
      const int count = std::min(CAROUSEL_COUNT, static_cast<int>(recentBooks.size()));
      if (count < 2) return;
      homeBook = (homeBook + direction + count) % count;
    } else {
      homeDock = (homeDock + direction + DOCK_COUNT) % DOCK_COUNT;
    }
    requestUpdate();
  };

  buttonNavigator.onPressAndContinuous({Button::ScreenUp}, [&] { vertical(-1); });
  buttonNavigator.onPressAndContinuous({Button::ScreenDown}, [&] { vertical(1); });
  buttonNavigator.onPressAndContinuous({Button::ScreenLeft}, [&] { horizontal(-1); });
  buttonNavigator.onPressAndContinuous({Button::ScreenRight}, [&] { horizontal(1); });
  constexpr std::array keys{Button::Back,       Button::Confirm,    Button::ScreenUp,
                            Button::ScreenDown, Button::ScreenLeft, Button::ScreenRight};
  const bool holdingButton =
      std::any_of(keys.begin(), keys.end(), [this](Button key) { return mappedInput.isPressed(key); });
  if (!navigating && !holdingButton) prepareProductivityBooks();
}

void HomeActivity::prepareProductivityBooks() {
  const int count = std::min(CAROUSEL_COUNT, static_cast<int>(recentBooks.size()));
  const bool dashboard = homePanel == ProductivityPanel::Dashboard;
  const bool progressPanel = homePanel == ProductivityPanel::Progress;
  if ((!dashboard && !progressPanel) || (homeProgressNext >= count && (!dashboard || homeCoverNext >= count))) return;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock() || !firstRenderDone) return;
  }

  // Prepare one book operation after the first visible frame. Cache misses can
  // decode source cover images, so keep this work outside the render task.
  if (dashboard && homeCoverNext < homeProgressNext) {
    const int index = homeCoverNext++;
    RecentBook book = recentBooks[index];
    bool showing = false;
    Rect popup{};
    loadGridCover(book, THUMB_HEIGHT, showing, popup, false);
    if (book.coverBmpPath.empty()) return;
    RenderLock lock;
    recentBooks[index].coverBmpPath = std::move(book.coverBmpPath);
    homeCoverReady[index] = true;
    requestUpdate();
  } else {
    const int index = homeProgressNext++;
    const int progress = loadBookProgress(recentBooks[index].path);
    if (progress < 0) return;
    RenderLock lock;
    homeProgress[index] = progress;
    if (progressPanel || homeBook == index) requestUpdate();
  }
}

void HomeActivity::renderProductivityHome() {
  const auto view = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const bool compact = view.height < 600;
  const int headerHeight = compact ? 42 : 60;
  const int margin = compact ? 12 : 16;
  const int x = view.x + margin;
  const int width = view.width - 2 * margin;
  renderer.clearScreen();

  if (homePanel == ProductivityPanel::Dashboard) {
    std::tm local{};
    const bool clockReady = trustedtime::liveClockThisBoot();
    if (clockReady) {
      const auto now = time(nullptr);
      if (BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3 ||
          BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3Uc8279) {
        localtime_r(&now, &local);
      } else {
        const auto adjusted = now + homeUtcOffset * 60L;
        gmtime_r(&adjusted, &local);
      }
    }
    statusBar(renderer, Rect{view.x, view.y, view.width, headerHeight}, clockReady ? &local : nullptr);

    const int stripHeight = compact ? 33 : 43;
    const int stripY = view.y + headerHeight + margin;
    const int deckY = stripY + stripHeight + (compact ? 8 : 18);
    const int dockHeight = compact ? 69 : 79;
    const int dockY = view.y + view.height - dockHeight;
    const int textHeight = compact ? 83 : 114;
    const int infoY = dockY - textHeight;
    const int marksY = infoY - 12;
    const int deckHeight = marksY - deckY - (compact ? 5 : 13);
    const int count = std::min(CAROUSEL_COUNT, static_cast<int>(recentBooks.size()));
    const int stripWidth = count > 1 ? width - 2 * (stripHeight + 6) : width;
    if (count > 0) {
      renderer.fillRect(x, stripY, stripWidth, stripHeight, homeDock < 0);
      if (homeDock >= 0) renderer.drawRect(x, stripY, stripWidth, stripHeight, 2, true);
      centered(renderer, Rect{x, stripY, stripWidth, stripHeight}, UI_10_FONT_ID, tr(STR_CONTINUE_READING),
               homeDock >= 0, EpdFontFamily::BOLD);
    }
    if (count > 1) {
      arrow(renderer, Rect{x + stripWidth + 6, stripY, stripHeight, stripHeight}, -1);
      arrow(renderer, Rect{x + width - stripHeight, stripY, stripHeight, stripHeight}, 1);
    }

    const int mid = view.x + view.width / 2;
    const int frontW = std::min(width * 56 / 100, deckHeight * 70 / 100);
    const int sideHeight = deckHeight * 81 / 100;
    const int sideWidth = std::min(width * 41 / 100, sideHeight * 69 / 100);
    const int sideY = deckY + (deckHeight - sideHeight) / 2;
    const int sideOffset = std::min((width - sideWidth) / 2, frontW / 2 + sideWidth / 4);
    if (count > 1) {
      const int previous = (homeBook + count - 1) % count;
      cover(renderer, Rect{mid - sideOffset - sideWidth / 2, sideY, sideWidth, sideHeight}, &recentBooks[previous],
            false, homeCoverReady[previous]);
    }
    if (count > 2) {
      const int next = (homeBook + 1) % count;
      cover(renderer, Rect{mid + sideOffset - sideWidth / 2, sideY, sideWidth, sideHeight}, &recentBooks[next], false,
            homeCoverReady[next]);
    }
    if (count > 0) {
      const auto& book = recentBooks[homeBook];
      cover(renderer, Rect{mid - frontW / 2, deckY, frontW, deckHeight}, &book, true, homeCoverReady[homeBook]);
      for (int i = 0; i < count; ++i) {
        const int dot = mid - count * 6 + i * 12;
        if (i == homeBook)
          renderer.fillRect(dot, marksY, 6, 6);
        else
          renderer.drawRect(dot, marksY, 6, 6);
      }
      const int titleH = compact ? 25 : 36;
      const int authorH = compact ? 23 : 30;
      centered(renderer, Rect{x, infoY, width, titleH}, compact ? UI_12_FONT_ID : NOTOSANS_16_FONT_ID,
               book.title.c_str(), true, EpdFontFamily::BOLD);
      centered(renderer, Rect{x, infoY + titleH, width, authorH}, UI_10_FONT_ID, book.author.c_str());
      progressBar(renderer, Rect{x + 20, infoY + titleH + authorH + 3, width - 40, 24}, homeProgress[homeBook]);
    } else {
      const int emptyHeight = std::min(106, deckHeight - 32);
      cover(renderer, Rect{mid - 35, deckY + (deckHeight - emptyHeight) / 2, 70, emptyHeight}, nullptr, true);
      centered(renderer, Rect{x, infoY, width, 32}, UI_12_FONT_ID, tr(STR_PRODUCTIVITY_NO_BOOK));
    }

    renderer.drawLine(x, dockY - 1, x + width - 1, dockY - 1);
    const int tileWidth = width / DOCK_COUNT;
    for (int i = 0; i < DOCK_COUNT; ++i) {
      const int cx = x + i * tileWidth + tileWidth / 2;
      const int iconY = dockY + (compact ? 23 : 29);
      const bool selected = homeDock == i;
      if (selected) renderer.fillRoundedRect(cx - 21, iconY - 20, 42, 40, 6, Color::Black);
      icon(renderer, static_cast<Dock>(i), cx, iconY, !selected);
      centered(renderer, Rect{x + i * tileWidth, iconY + 21, tileWidth, 20}, SMALL_FONT_ID,
               dockLabel(static_cast<Dock>(i)), true, EpdFontFamily::BOLD);
    }
  } else {
    renderProductivityPanel(view);
  }

  const bool horizontal = homePanel == ProductivityPanel::Apps ||
                          (homePanel == ProductivityPanel::Dashboard && (homeDock >= 0 || recentBooks.size() > 1));
  const char* back =
      homePanel == ProductivityPanel::Dashboard ? (hasContinueReading ? tr(STR_RESUME) : "") : tr(STR_BACK);
  const auto labels = mappedInput.mapDirectionalLabels(back, tr(STR_SELECT), horizontal ? "<" : "",
                                                       horizontal ? ">" : "", tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(!firstRenderDone ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  firstRenderDone = true;
}

void HomeActivity::renderProductivityPanel(const Rect& view) const {
  const bool apps = homePanel == ProductivityPanel::Apps;
  const bool progress = homePanel == ProductivityPanel::Progress;
  const char* title = dockLabel(apps ? Dock::Apps : progress ? Dock::Progress : Dock::Recents);
  constexpr int HEADER = 46;
  constexpr int ROW_HEIGHT = 47;
  renderer.fillRect(view.x, view.y, view.width, HEADER);
  renderer.drawText(UI_12_FONT_ID, view.x + 15, view.y + 10, title, false, EpdFontFamily::BOLD);
  const int width = view.width - 32;
  const int x = view.x + 16;
  if (apps) {
    constexpr int gap = 10;
    const int tileWidth = (width - 2 * gap) / APP_COLUMNS;
    const int tileHeight = std::min(108, (view.height - HEADER - 3 * gap) / 2);
    for (int row = 0; row < APP_COUNT + hasLibrarySlot(); ++row) {
      const Rect tile{x + (row % APP_COLUMNS) * (tileWidth + gap),
                      view.y + HEADER + gap + (row / APP_COLUMNS) * (tileHeight + gap), tileWidth, tileHeight};
      const bool selected = homePanelRow == row;
      if (selected)
        renderer.fillRoundedRect(tile.x, tile.y, tile.width, tile.height, 7, Color::Black);
      else
        renderer.drawRoundedRect(tile.x, tile.y, tile.width, tile.height, 2, 7, true);
      appIcon(renderer, static_cast<App>(row), tile.x + tile.width / 2, tile.y + tile.height / 3, !selected);
      centered(renderer, Rect{tile.x + 4, tile.y + tile.height * 2 / 3, tile.width - 8, 22}, UI_10_FONT_ID,
               appLabel(static_cast<App>(row), hasPlugins), !selected, EpdFontFamily::BOLD);
    }
    return;
  }
  const int count =
      std::min(static_cast<int>(recentBooks.size()), progress ? CAROUSEL_COUNT : RecentBooksStore::MAX_RECENT_BOOKS);
  if (count == 0) {
    centered(renderer, Rect{x, view.y + HEADER + 16, width, 35}, UI_12_FONT_ID, tr(STR_PRODUCTIVITY_NO_BOOK));
  }
  const int visible = std::max(1, (view.height - HEADER - 22) / ROW_HEIGHT);
  const int first = std::max(0, homePanelRow - visible + 1);
  for (int row = first; row < std::min(count, first + visible); ++row) {
    const int y = view.y + HEADER + 11 + (row - first) * ROW_HEIGHT;
    const bool highlighted = homePanelRow == row;
    if (highlighted)
      renderer.fillRoundedRect(x, y, width, ROW_HEIGHT - 4, 5, Color::Black);
    else
      renderer.drawRect(x, y, width, ROW_HEIGHT - 4);
    const auto label =
        renderer.truncatedText(UI_12_FONT_ID, recentBooks[row].title.c_str(), width - (progress ? 83 : 22));
    renderer.drawText(UI_12_FONT_ID, x + 10, y + 8, label.c_str(), !highlighted);
    if (progress) {
      char value[8] = "--";
      if (homeProgress[row] >= 0) snprintf(value, sizeof(value), "%d%%", homeProgress[row]);
      centered(renderer, Rect{x + width - 64, y, 58, ROW_HEIGHT - 4}, UI_10_FONT_ID, value, !highlighted);
    }
  }
}
