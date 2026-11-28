#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>

#include "HomeActivity.h"
#include "InkOsVersion.h"
#include "activities/productivity/ProductivityActivities.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
using Button = MappedInputManager::Button;

enum class Tile { Calendar, Habits, Pomodoro, Library, Files, Settings, Transfer, Online, Book };

constexpr Tile GRID[] = {Tile::Calendar, Tile::Habits, Tile::Pomodoro, Tile::Library, Tile::Files, Tile::Settings};

void lineIcon(const GfxRenderer& renderer, Tile icon, int cx, int cy, bool ink) {
  const auto line = [&](int x1, int y1, int x2, int y2) {
    renderer.drawLine(cx + x1, cy + y1, cx + x2, cy + y2, 2, ink);
  };
  const auto box = [&](int x, int y, int w, int h) { renderer.drawRoundedRect(cx + x, cy + y, w, h, 2, 3, ink); };
  switch (icon) {
    case Tile::Calendar:
      box(-16, -13, 32, 29);
      line(-16, -4, 15, -4);
      line(-8, -17, -8, -9);
      line(8, -17, 8, -9);
      line(-6, 4, -6, 7);
      line(2, 4, 2, 7);
      line(10, 4, 10, 7);
      break;
    case Tile::Habits:
      for (int y : {-10, 0, 10}) {
        line(-15, y, -12, y + 3);
        line(-12, y + 3, -7, y - 3);
        line(-1, y, 15, y);
      }
      break;
    case Tile::Pomodoro:
      renderer.drawRoundedRect(cx - 14, cy - 11, 28, 28, 2, 13, ink);
      line(0, -11, 0, -17);
      line(-5, -17, 5, -17);
      line(0, 2, 5, -5);
      break;
    case Tile::Library:
      box(-15, -14, 8, 29);
      box(-5, -14, 8, 29);
      box(5, -14, 11, 29);
      line(-13, 8, -9, 8);
      line(-3, 8, 0, 8);
      line(7, 8, 13, 8);
      break;
    case Tile::Files:
      box(-17, -9, 34, 24);
      line(-13, -10, -13, -15);
      line(-13, -15, -4, -15);
      line(-4, -15, 1, -10);
      break;
    case Tile::Settings:
      for (int y : {-10, 0, 10}) line(-16, y, 16, y);
      renderer.fillRect(cx - 8, cy - 14, 5, 8, ink);
      renderer.fillRect(cx + 6, cy - 4, 5, 8, ink);
      renderer.fillRect(cx - 1, cy + 6, 5, 8, ink);
      break;
    case Tile::Transfer:
    case Tile::Online:
      break;
    case Tile::Book:
      box(-16, -12, 32, 24);
      line(0, -12, 0, 11);
      line(-11, -5, -4, -5);
      line(4, -5, 11, -5);
      break;
  }
}

const char* tileLabel(Tile tile) {
  switch (tile) {
    case Tile::Calendar:
      return tr(STR_PRODUCTIVITY_CALENDAR);
    case Tile::Habits:
      return tr(STR_PRODUCTIVITY_HABITS);
    case Tile::Pomodoro:
      return tr(STR_PRODUCTIVITY_POMODORO);
    case Tile::Library:
      return tr(STR_LIBRARY);
    case Tile::Files:
      return tr(STR_PRODUCTIVITY_FILES);
    case Tile::Settings:
      return tr(STR_SETTINGS_TITLE);
    case Tile::Transfer:
      return tr(STR_FILE_TRANSFER);
    case Tile::Online:
      return tr(STR_OPDS_BROWSER);
    case Tile::Book:
      return tr(STR_CONTINUE_READING);
  }
  return "";
}
}  // namespace

void HomeActivity::enterProductivityHome() {
  loadRecentBooks(1);
  hasContinueReading = !recentBooks.empty();
  const int base = hasContinueReading;
  switch (initialMenuItem) {
    case HomeMenuItem::NONE:
      selectorIndex = 0;
      break;
    case HomeMenuItem::LIBRARY:
      selectorIndex = base + 3;
      break;
    case HomeMenuItem::FILE_BROWSER:
      selectorIndex = base + 4;
      break;
    case HomeMenuItem::SETTINGS_MENU:
      selectorIndex = base + 5;
      break;
    case HomeMenuItem::FILE_TRANSFER:
      selectorIndex = base + 6;
      break;
    case HomeMenuItem::OPDS_BROWSER:
      selectorIndex = base + (hasLibrarySlot() ? 7 : 3);
      break;
  }
  requestUpdate();
}

void HomeActivity::loopProductivityHome() {
  if (mappedInput.wasReleased(Button::Back) && hasContinueReading) {
    onRecentBookSelected(recentBooks[0].path);
    return;
  }

  const int base = hasContinueReading;
  const int total = base + std::size(GRID) + 1 + hasLibrarySlot();
  if (mappedInput.wasReleased(Button::Confirm)) {
    const int index = selectorIndex - base;
    if (index < 0) {
      onRecentBookSelected(recentBooks[0].path);
      return;
    }
    const auto tile = index < static_cast<int>(std::size(GRID))    ? GRID[index]
                      : index == static_cast<int>(std::size(GRID)) ? Tile::Transfer
                                                                   : Tile::Online;
    bool opened = true;
    switch (tile) {
      case Tile::Calendar:
        opened = openProductivityApp(ProductivityApp::Calendar, renderer, mappedInput);
        break;
      case Tile::Habits:
        opened = openProductivityApp(ProductivityApp::Habits, renderer, mappedInput);
        break;
      case Tile::Pomodoro:
        opened = openProductivityApp(ProductivityApp::Pomodoro, renderer, mappedInput);
        break;
      case Tile::Library:
        onLibraryOpen();
        break;
      case Tile::Files:
        onFileBrowserOpen();
        break;
      case Tile::Settings:
        onSettingsOpen();
        break;
      case Tile::Transfer:
        onFileTransferOpen();
        break;
      case Tile::Online:
        hasPlugins ? onPluginsOpen() : onOpdsBrowserOpen();
        break;
      case Tile::Book:
        break;
    }
    if (!opened) {
      RenderLock lock;
      GUI.drawPopup(renderer, tr(STR_MEMORY_ERROR));
    }
    return;
  }

  const auto move = [this](int selection) {
    RenderLock lock;
    if (selection == selectorIndex) return;
    selectorIndex = selection;
    requestUpdate();
  };
  buttonNavigator.onPressAndContinuous({Button::Left},
                                       [&] { move(ButtonNavigator::previousIndex(selectorIndex, total)); });
  buttonNavigator.onPressAndContinuous({Button::Right},
                                       [&] { move(ButtonNavigator::nextIndex(selectorIndex, total)); });
  buttonNavigator.onPressAndContinuous({Button::Up}, [&] { move(std::max(0, selectorIndex - 3)); });
  buttonNavigator.onPressAndContinuous(
      {Button::Down}, [&] { move(selectorIndex < base ? base : std::min(total - 1, selectorIndex + 3)); });
}

void HomeActivity::renderProductivityHome() {
  const auto& theme = UITheme::getInstance();
  const auto& metrics = theme.getMetrics();
  const Rect view = theme.getContentArea(renderer);
  const int width = view.width;
  const int x0 = view.x + 20;
  const int innerWidth = width - 40;
  const int headerHeight = std::max(42, metrics.homeTopPadding);
  const int availableHeight = renderer.getScreenHeight() - headerHeight - metrics.buttonHintsHeight;
  const int cardHeight = std::min(176, availableHeight / 3);
  const int cardY = headerHeight + 10;
  const int gridY = cardY + cardHeight + 20;
  const int step = innerWidth / 3;
  const int tileHeight = std::min(116, std::max(68, (availableHeight - cardHeight - 91) / 2));
  const int base = hasContinueReading;

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, 0, renderer.getScreenWidth(), headerHeight}, inkos::NAME, nullptr, false);

  const bool bookSelected = hasContinueReading && selectorIndex == 0;
  renderer.drawRoundedRect(x0, cardY, innerWidth, cardHeight, bookSelected ? 4 : 1, 12, true);
  const int bookWidth = std::min(100, innerWidth / 3);
  renderer.fillRoundedRect(x0 + 12, cardY + 12, bookWidth, cardHeight - 24, 8, Color::Black);
  lineIcon(renderer, Tile::Book, x0 + 12 + bookWidth / 2, cardY + cardHeight / 2, false);
  const int bookX = x0 + bookWidth + 26;
  const int bookTextWidth = x0 + innerWidth - bookX - 12;
  renderer.drawText(UI_10_FONT_ID, bookX, cardY + 18, tileLabel(Tile::Book));
  if (hasContinueReading) {
    const auto& book = recentBooks[0];
    const auto title = renderer.truncatedText(UI_12_FONT_ID, book.title.c_str(), bookTextWidth, EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, bookX, cardY + std::min(54, cardHeight / 3), title.c_str(), true,
                      EpdFontFamily::BOLD);
    const auto author = renderer.truncatedText(UI_10_FONT_ID, book.author.c_str(), bookTextWidth);
    renderer.drawText(UI_10_FONT_ID, bookX, cardY + std::min(87, cardHeight * 2 / 3), author.c_str());
  } else {
    renderer.drawText(UI_12_FONT_ID, bookX, cardY + std::min(54, cardHeight / 3), tr(STR_PRODUCTIVITY_NO_BOOK));
  }

  for (size_t index = 0; index < std::size(GRID); ++index) {
    const int cx = x0 + step * (index % 3) + step / 2;
    const int y = gridY + tileHeight * (index / 3);
    const int iconSize = std::min(68, tileHeight - 26);
    const bool selected = selectorIndex == base + static_cast<int>(index);
    if (selected) {
      renderer.fillRoundedRect(cx - iconSize / 2, y, iconSize, iconSize, 12, Color::Black);
    } else {
      renderer.drawRoundedRect(cx - iconSize / 2, y, iconSize, iconSize, 1, 12, true);
    }
    lineIcon(renderer, GRID[index], cx, y + iconSize / 2, !selected);
    const auto label = renderer.truncatedText(UI_10_FONT_ID, tileLabel(GRID[index]), step - 6);
    renderer.drawText(UI_10_FONT_ID, cx - renderer.getTextWidth(UI_10_FONT_ID, label.c_str()) / 2, y + iconSize + 5,
                      label.c_str());
  }

  const int linksY = gridY + 2 * tileHeight + 5;
  const auto drawLink = [&](int index, int x, const char* label) {
    const bool selected = selectorIndex == base + index;
    const int available = innerWidth / (hasLibrarySlot() ? 2 : 1) - 4;
    const auto text = renderer.truncatedText(UI_10_FONT_ID, label, available - 12);
    if (selected) renderer.fillRoundedRect(x, linksY, available, 27, 5, Color::Black);
    renderer.drawText(UI_10_FONT_ID, x + 6, linksY + 4, text.c_str(), !selected);
  };
  drawLink(6, x0, tileLabel(Tile::Transfer));
  if (hasLibrarySlot()) drawLink(7, x0 + innerWidth / 2, hasPlugins ? tr(STR_PLUGINS) : tileLabel(Tile::Online));

  const auto labels = mappedInput.mapLabels(hasContinueReading ? tr(STR_RESUME) : "", tr(STR_SELECT), tr(STR_DIR_LEFT),
                                            tr(STR_DIR_RIGHT));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(!firstRenderDone ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  firstRenderDone = true;
}
