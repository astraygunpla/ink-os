#include "ProductivityActivities.h"

#include <Arduino.h>
#include <FontCacheManager.h>
#include <HalDisplay.h>
#include <I18n.h>
#include <Memory.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <optional>

#include "ProductivityStorage.h"
#include "activities/Activity.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/ButtonNavigator.h"

namespace {
using namespace productivity;
using Button = MappedInputManager::Button;

class ToolActivity : public Activity {
 protected:
  ButtonNavigator navigation;
  const StrId title;
  bool firstFrame = true;

  ToolActivity(const char* name, const StrId title, GfxRenderer& renderer, MappedInputManager& input)
      : Activity(name, renderer, input), title(title) {}

  Rect beginFrame() {
    auto& theme = UITheme::getInstance();
    const auto& metrics = theme.getMetrics();
    const Rect content = theme.getContentArea(renderer);
    const int headerHeight = std::max(48, metrics.homeTopPadding);
    renderer.clearScreen();
    GUI.drawHeader(renderer, Rect{0, 0, renderer.getScreenWidth(), headerHeight}, I18N.get(title));
    return Rect{content.x + 16, headerHeight + 8, content.width - 32,
                renderer.getScreenHeight() - headerHeight - metrics.buttonHintsHeight - 16};
  }

  void endFrame(const char* confirm, const char* left = "", const char* right = "") {
    const auto hints = mappedInput.mapLabels(tr(STR_BACK), confirm, left, right);
    GUI.drawButtonHints(renderer, hints.btn1, hints.btn2, hints.btn3, hints.btn4);
    renderer.displayBuffer(firstFrame ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
    firstFrame = false;
  }

  void text(int font, int x, int y, int width, const char* value, bool black = true) const {
    const auto label = renderer.truncatedText(font, value, width);
    renderer.drawText(font, x, y, label.c_str(), black);
  }
};

class CalendarActivity final : public ToolActivity {
 public:
  CalendarActivity(GfxRenderer& renderer, MappedInputManager& input)
      : ToolActivity("ProductivityCalendar", StrId::STR_PRODUCTIVITY_CALENDAR, renderer, input) {}

  void onEnter() override {
    Activity::onEnter();
    RenderLock lock;
    loadAgenda(agenda);
    requestUpdate();
  }

  void prepareForSleep() override { stopSync(); }

  void onExit() override {
    stopSync();
    Activity::onExit();
  }

  bool preventAutoSleep() override { return sync != nullptr; }

  void loop() override {
    if (sync) {
      if (mappedInput.wasReleased(Button::Back)) {
        stopSync();
        setStatus(StrId::STR_PRODUCTIVITY_SYNC_CANCELLED);
      } else if (const auto result = sync->poll()) {
        finishSync(*result);
      }
      return;
    }
    if (mappedInput.wasReleased(Button::Back)) {
      finish();
      return;
    }
    if (mappedInput.wasReleased(Button::Confirm)) {
      requestSync();
      return;
    }
    navigation.onNext([this] {
      RenderLock lock;
      if (offset < lastOffset) {
        ++offset;
        requestUpdate();
      }
    });
    navigation.onPrevious([this] {
      RenderLock lock;
      if (offset > 0) {
        --offset;
        requestUpdate();
      }
    });
  }

  void render(RenderLock&&) override {
    const auto body = beginFrame();
    int y = body.y;
    if (status) {
      text(UI_12_FONT_ID, body.x, y, body.width, I18N.get(*status));
      y += 36;
    }
    if (agenda.syncedDay == INVALID_DAY) {
      text(UI_12_FONT_ID, body.x, y, body.width, tr(STR_PRODUCTIVITY_AGENDA_EMPTY));
    } else {
      char day[11];
      formatDay(agenda.syncedDay, day);
      char synced[128];
      snprintf(synced, sizeof(synced), tr(STR_PRODUCTIVITY_SYNCED_DAY), day);
      text(UI_10_FONT_ID, body.x, y, body.width, synced);
      y += 27;
      if (agenda.partial) {
        text(UI_10_FONT_ID, body.x, y, body.width, tr(STR_PRODUCTIVITY_AGENDA_PARTIAL));
        y += 27;
      }
      if (agenda.count == 0) text(UI_12_FONT_ID, body.x, y, body.width, tr(STR_PRODUCTIVITY_NO_EVENTS));

      const int rowHeight = std::max(42, renderer.getLineHeight(UI_12_FONT_ID) + 27);
      const int visible = std::max(1, (body.y + body.height - y) / rowHeight);
      lastOffset = std::max(0, agenda.count - visible);
      offset = std::min(offset, lastOffset);
      for (int index = offset; index < std::min<int>(agenda.count, offset + visible); ++index) {
        const auto& event = agenda.events[index];
        formatDay(event.day, day);
        char when[64];
        if (event.minute < 0) {
          snprintf(when, sizeof(when), "%s   %s", day, tr(STR_PRODUCTIVITY_ALL_DAY));
        } else {
          snprintf(when, sizeof(when), "%s   %02d:%02d", day, event.minute / 60, event.minute % 60);
        }
        text(UI_10_FONT_ID, body.x, y, body.width, when);
        text(UI_12_FONT_ID, body.x, y + 21, body.width,
             event.title[0] ? event.title : tr(STR_PRODUCTIVITY_UNTITLED_EVENT));
        renderer.drawLine(body.x, y + rowHeight - 5, body.x + body.width, y + rowHeight - 5);
        y += rowHeight;
      }
    }
    if (status == StrId::STR_PRODUCTIVITY_SYNCING) {
      endFrame("");
    } else {
      endFrame(tr(STR_PRODUCTIVITY_SYNC), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
    }
  }

 private:
  Agenda agenda;
  CalendarConfig config;
  std::unique_ptr<CalendarSync> sync;
  int offset = 0;
  int lastOffset = 0;
  bool ownsWifi = false;
  std::optional<StrId> status;

  void setStatus(StrId value) {
    RenderLock lock;
    status = value;
    requestUpdate();
  }

  void requestSync() {
    if (!loadCalendarConfig(config)) {
      setStatus(StrId::STR_PRODUCTIVITY_CONFIGURE_CALENDAR);
      return;
    }
    if (WiFi.status() == WL_CONNECTED) {
      beginSync();
      return;
    }
    auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
    if (!wifi) {
      setStatus(StrId::STR_MEMORY_ERROR);
      return;
    }
    ownsWifi = true;
    startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
      if (!result.isCancelled && WiFi.status() == WL_CONNECTED) {
        beginSync();
      } else {
        finishWifi();
        setStatus(StrId::STR_PRODUCTIVITY_SYNC_CANCELLED);
      }
    });
  }

  void finishWifi() {
    if (!ownsWifi) return;
    releaseCalendarWifi();
    ownsWifi = false;
  }

  void stopSync() {
    sync.reset();
    finishWifi();
  }

  void beginSync() {
    {
      RenderLock lock;
      if (auto* cache = renderer.getFontCacheManager()) cache->releaseSdFontCaches();
    }
    sync = makeUniqueNoThrow<CalendarSync>(config);
    if (!sync) {
      stopSync();
      setStatus(StrId::STR_MEMORY_ERROR);
      return;
    }
    setStatus(StrId::STR_PRODUCTIVITY_SYNCING);
  }

  void finishSync(SyncResult result) {
    RenderLock lock;
    switch (result) {
      case SyncResult::Ok:
        agenda = sync->data();
        offset = 0;
        status.reset();
        break;
      case SyncResult::Clock:
        status = StrId::STR_PRODUCTIVITY_CLOCK_ERROR;
        break;
      case SyncResult::Network:
        status = StrId::STR_SYNC_FAILED_MSG;
        break;
      case SyncResult::InvalidCalendar:
        status = StrId::STR_PRODUCTIVITY_INVALID_ICS;
        break;
      case SyncResult::SdError:
        status = StrId::STR_PRODUCTIVITY_STORAGE_ERROR;
        break;
      case SyncResult::Memory:
        status = StrId::STR_MEMORY_ERROR;
        break;
    }
    lock.unlock();
    stopSync();
    requestUpdate();
  }
};

class HabitsActivity final : public ToolActivity {
 public:
  HabitsActivity(GfxRenderer& renderer, MappedInputManager& input)
      : ToolActivity("ProductivityHabits", StrId::STR_PRODUCTIVITY_HABITS, renderer, input) {}

  void onEnter() override {
    Activity::onEnter();
    RenderLock lock;
    const Day live = currentDay();
    selectDay(live == INVALID_DAY ? lastHabitDay() : live);
    if (!loadHabits(habits, count)) {
      count = 0;
      status = StrId::STR_PRODUCTIVITY_STORAGE_ERROR;
    }
    requestUpdate();
  }

  void loop() override {
    if (mappedInput.wasReleased(Button::Back)) {
      finish();
      return;
    }
    if (mappedInput.wasReleased(Button::Confirm)) {
      selectRow();
      return;
    }
    if (mappedInput.wasReleased(Button::Left) || mappedInput.wasReleased(Button::Right)) {
      if (day == INVALID_DAY) {
        askDate();
      } else {
        RenderLock lock;
        const Day candidate = day + (mappedInput.wasReleased(Button::Left) ? -1 : 1);
        if (candidate >= 0 && candidate <= parseDay("21991231")) selectDay(candidate);
        requestUpdate();
      }
      return;
    }
    if (mappedInput.wasReleased(Button::Up) || mappedInput.wasReleased(Button::Down)) {
      RenderLock lock;
      const int total = count + (count < HABIT_LIMIT) + 1;  // Change date is always present.
      selected = mappedInput.wasReleased(Button::Up) ? ButtonNavigator::previousIndex(selected, total)
                                                     : ButtonNavigator::nextIndex(selected, total);
      requestUpdate();
    }
  }

  void render(RenderLock&&) override {
    const auto body = beginFrame();
    char selectedDay[11];
    const char* dateLabel = tr(STR_PRODUCTIVITY_DATE_UNSET);
    if (day != INVALID_DAY) {
      formatDay(day, selectedDay);
      dateLabel = selectedDay;
    }
    renderer.drawText(NOTOSANS_18_FONT_ID, body.x, body.y, dateLabel);
    if (status) {
      text(UI_10_FONT_ID, body.x, body.y + 33, body.width, I18N.get(*status));
    } else if (day != INVALID_DAY && !dateVerified) {
      text(UI_10_FONT_ID, body.x, body.y + 33, body.width, tr(STR_PRODUCTIVITY_CHECK_DATE));
    }

    const int gridX = body.x + body.width / 2;
    const int step = (body.x + body.width - gridX) / 7;
    int y = body.y + 66;
    if (day != INVALID_DAY) {
      for (int col = 0; col < 7; ++col) {
        char iso[11];
        formatDay(day - 6 + col, iso);
        renderer.drawText(UI_10_FONT_ID, gridX + col * step, y, iso + 8);
      }
    }
    y += 28;
    const int spacing = std::min(51, std::max(21, (body.y + body.height - y) / (HABIT_LIMIT + 1)));
    const int total = count + (count < HABIT_LIMIT) + 1;
    for (int row = 0; row < total; ++row) {
      const bool active = row == selected;
      if (active) renderer.fillRoundedRect(body.x, y, body.width, spacing - 3, 5, Color::Black);
      const bool isHabit = row < count;
      const char* label = isHabit            ? habits[row].data()
                          : row == total - 1 ? tr(STR_PRODUCTIVITY_CHANGE_DATE)
                                             : tr(STR_PRODUCTIVITY_ADD_HABIT);
      text(UI_12_FONT_ID, body.x + 8, y + (spacing - renderer.getLineHeight(UI_12_FONT_ID)) / 2,
           isHabit ? gridX - body.x - 12 : body.width - 16, label, !active);
      if (isHabit && day != INVALID_DAY) {
        const int size = std::clamp(step - 7, 8, 18);
        const int boxY = y + (spacing - size) / 2;
        for (int col = 0; col < 7; ++col) {
          const int x = gridX + col * step;
          if (week[col] & (1u << row)) {
            renderer.fillRect(x, boxY, size, size, !active);
          } else {
            renderer.drawRect(x, boxY, size, size, !active);
          }
        }
      }
      y += spacing;
    }
    endFrame(tr(STR_SELECT), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT));
  }

 private:
  HabitNames habits{};
  std::array<uint8_t, 7> week{};
  int count = 0;
  int selected = 0;
  Day day = INVALID_DAY;
  bool dateVerified = false;
  std::optional<StrId> status;

  void selectDay(Day value) {
    day = value;
    dateVerified = day == currentDay();
    week.fill(0);
    if (day == INVALID_DAY) return;
    status.reset();
    for (int col = 0; col < 7; ++col) {
      const Day target = day - 6 + col;
      if (target >= 0 && !loadHabitMarks(target, week[col])) status = StrId::STR_PRODUCTIVITY_STORAGE_ERROR;
    }
  }

  void selectRow() {
    if (selected == count + (count < HABIT_LIMIT)) {
      askDate();
      return;
    }
    if (selected == count) {
      askHabit();
      return;
    }
    if (day == INVALID_DAY) {
      askDate();
      return;
    }

    RenderLock lock;
    uint8_t current = 0;
    bool existed = false;
    if (!loadHabitMarks(day, current, &existed)) {
      status = StrId::STR_PRODUCTIVITY_STORAGE_ERROR;
    } else {
      const uint8_t updated = current ^ (1u << selected);
      if (saveHabitMarks(day, updated, existed)) {
        week.back() = updated;
        status.reset();
        if (!saveHabitDay(day)) status = StrId::STR_PRODUCTIVITY_STORAGE_ERROR;
      } else {
        status = StrId::STR_PRODUCTIVITY_STORAGE_ERROR;
      }
    }
    requestUpdate();
  }

  void askDate() {
    char iso[11] = {};
    if (day != INVALID_DAY) formatDay(day, iso);
    auto keyboard =
        makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_PRODUCTIVITY_DATE_INPUT), iso, 10);
    if (!keyboard) {
      RenderLock lock;
      status = StrId::STR_MEMORY_ERROR;
      requestUpdate();
      return;
    }
    startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
      if (result.isCancelled) return;
      const auto value = parseDay(std::get<KeyboardResult>(result.data).text);
      RenderLock lock;
      if (value != INVALID_DAY) {
        selectDay(value);
        dateVerified = true;
        if (!saveHabitDay(value)) status = StrId::STR_PRODUCTIVITY_STORAGE_ERROR;
      } else {
        status = StrId::STR_PRODUCTIVITY_DATE_ERROR;
      }
      requestUpdate();
    });
  }

  void askHabit() {
    auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_PRODUCTIVITY_ADD_HABIT), "",
                                                             HABIT_NAME_LENGTH);
    if (!keyboard) {
      RenderLock lock;
      status = StrId::STR_MEMORY_ERROR;
      requestUpdate();
      return;
    }
    startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
      if (result.isCancelled) return;
      RenderLock lock;
      const auto& name = std::get<KeyboardResult>(result.data).text;
      if (name.find_first_not_of(" \t") == std::string::npos) return;
      int loaded = 0;
      if (addHabit(name) && loadHabits(habits, loaded)) {
        count = loaded;
        status.reset();
      } else {
        status = StrId::STR_PRODUCTIVITY_STORAGE_ERROR;
      }
      requestUpdate();
    });
  }
};

class PomodoroActivity final : public ToolActivity {
 public:
  PomodoroActivity(GfxRenderer& renderer, MappedInputManager& input)
      : ToolActivity("ProductivityPomodoro", StrId::STR_PRODUCTIVITY_POMODORO, renderer, input) {}

  bool preventAutoSleep() override { return state == State::Running; }

  void loop() override {
    if (mappedInput.wasReleased(Button::Back)) {
      finish();
      return;
    }
    const auto now = millis();
    const bool confirm = mappedInput.wasReleased(Button::Confirm);
    const bool left = mappedInput.wasReleased(Button::Left);
    const bool right = mappedInput.wasReleased(Button::Right);
    const bool phase = mappedInput.wasReleased(Button::Up) || mappedInput.wasReleased(Button::Down);
    const bool tick = state == State::Running &&
                      (now - started >= remainingMs || (remainingMs - (now - started) + 59999) / 60000 != shownMinutes);
    if (!confirm && !left && !right && !phase && !tick) return;

    RenderLock lock;
    if (state == State::Running) {
      const auto elapsed = now - started;
      if (elapsed >= remainingMs) {
        remainingMs = 0;
        shownMinutes = 0;
        state = State::Finished;
      } else if (confirm) {
        remainingMs -= elapsed;
        shownMinutes = (remainingMs + 59999) / 60000;
        state = State::Paused;
      } else {
        shownMinutes = (remainingMs - elapsed + 59999) / 60000;
      }
      requestUpdate();
      return;
    }
    if (confirm) {
      if (state == State::Finished) {
        focus = !focus;
        reset();
      }
      started = now;
      state = State::Running;
    } else if (state == State::Paused && right) {
      reset();
    } else if (state == State::Ready || state == State::Finished) {
      if (phase) focus = !focus;
      if (left || right) {
        int& duration = focus ? focusMinutes : restMinutes;
        duration = std::clamp(duration + (left ? -1 : 1), 1, 90);
      }
      reset();
    }
    requestUpdate();
  }

  void render(RenderLock&&) override {
    const auto body = beginFrame();
    const int center = body.y + body.height / 2;
    renderer.drawCenteredText(NOTOSANS_18_FONT_ID, center - 90,
                              focus ? tr(STR_PRODUCTIVITY_FOCUS) : tr(STR_PRODUCTIVITY_BREAK));
    char timer[32];
    snprintf(timer, sizeof(timer), tr(STR_PRODUCTIVITY_MINUTES), shownMinutes);
    renderer.drawCenteredText(NOTOSANS_18_FONT_ID, center - 37, timer, true, EpdFontFamily::BOLD);
    const int width = body.width * 2 / 3;
    const int left = body.x + (body.width - width) / 2;
    const int total = focus ? focusMinutes : restMinutes;
    renderer.drawRoundedRect(left, center + 4, width, 14, 2, 5, true);
    const int progress = (width - 8) * (total - shownMinutes) / total;
    if (progress > 0) renderer.fillRect(left + 4, center + 8, progress, 6);
    if (state == State::Finished) {
      renderer.drawCenteredText(UI_12_FONT_ID, center + 35, tr(STR_PRODUCTIVITY_TIMER_COMPLETE));
    } else if (state == State::Ready) {
      renderer.drawCenteredText(UI_10_FONT_ID, center + 35, tr(STR_PRODUCTIVITY_TIMER_PHASE_HINT));
    }

    switch (state) {
      case State::Ready:
        endFrame(tr(STR_PRODUCTIVITY_START), "−", "+");
        break;
      case State::Running:
        endFrame(tr(STR_PRODUCTIVITY_PAUSE));
        break;
      case State::Paused:
        endFrame(tr(STR_RESUME), "", tr(STR_PRODUCTIVITY_RESET));
        break;
      case State::Finished:
        endFrame(tr(STR_PRODUCTIVITY_NEXT_PHASE), "−", "+");
        break;
    }
  }

 private:
  enum class State { Ready, Running, Paused, Finished };
  State state = State::Ready;
  bool focus = true;
  int focusMinutes = 25;
  int restMinutes = 5;
  int shownMinutes = 25;
  unsigned long remainingMs = 25 * 60000UL;
  unsigned long started = 0;

  void reset() {
    shownMinutes = focus ? focusMinutes : restMinutes;
    remainingMs = shownMinutes * 60000UL;
    state = State::Ready;
  }
};
}  // namespace

bool openProductivityApp(ProductivityApp app, GfxRenderer& renderer, MappedInputManager& input) {
  std::unique_ptr<Activity> activity;
  switch (app) {
    case ProductivityApp::Calendar:
      activity = makeUniqueNoThrow<CalendarActivity>(renderer, input);
      break;
    case ProductivityApp::Habits:
      activity = makeUniqueNoThrow<HabitsActivity>(renderer, input);
      break;
    case ProductivityApp::Pomodoro:
      activity = makeUniqueNoThrow<PomodoroActivity>(renderer, input);
      break;
  }
  if (!activity) return false;
  activityManager.pushActivity(std::move(activity));
  return true;
}
