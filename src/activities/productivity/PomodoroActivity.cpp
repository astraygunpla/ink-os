#include "PomodoroActivity.h"

#include <Arduino.h>
#include <HalDisplay.h>
#include <I18n.h>

#include <algorithm>
#include <array>
#include <cstdio>

#include "ProductivityStorage.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
using Button = MappedInputManager::Button;
using productivity::PomodoroDurations;
using productivity::PomodoroPhase;
using productivity::PomodoroTimer;

constexpr int PHASE_COUNT = 3;
constexpr std::array<std::array<uint8_t, 7>, 10> DIGITS{{
    {14, 27, 27, 27, 27, 27, 14},
    {6, 14, 6, 6, 6, 6, 15},
    {14, 27, 3, 6, 12, 24, 31},
    {30, 3, 3, 14, 3, 3, 30},
    {6, 14, 26, 26, 31, 2, 2},
    {31, 24, 24, 30, 3, 3, 30},
    {14, 24, 24, 30, 27, 27, 14},
    {31, 3, 6, 6, 12, 12, 12},
    {14, 27, 27, 14, 27, 27, 14},
    {14, 27, 27, 15, 3, 3, 14},
}};

const char* phaseLabel(PomodoroPhase phase) {
  switch (phase) {
    case PomodoroPhase::Focus:
      return tr(STR_POMODORO_FOCUS);
    case PomodoroPhase::ShortBreak:
      return tr(STR_POMODORO_SHORT);
    case PomodoroPhase::LongBreak:
      return tr(STR_POMODORO_LONG);
  }
  return "";
}

const char* stateLabel(PomodoroTimer::State state) {
  switch (state) {
    case PomodoroTimer::State::Ready:
      return tr(STR_POMODORO_READY);
    case PomodoroTimer::State::Running:
      return tr(STR_POMODORO_RUNNING);
    case PomodoroTimer::State::Paused:
      return tr(STR_POMODORO_PAUSED);
    case PomodoroTimer::State::Finished:
      return tr(STR_PRODUCTIVITY_TIMER_COMPLETE);
  }
  return "";
}

const char* primaryLabel(PomodoroTimer::State state) {
  switch (state) {
    case PomodoroTimer::State::Ready:
      return tr(STR_PRODUCTIVITY_START);
    case PomodoroTimer::State::Running:
      return tr(STR_PRODUCTIVITY_PAUSE);
    case PomodoroTimer::State::Paused:
      return tr(STR_RESUME);
    case PomodoroTimer::State::Finished:
      return tr(STR_PRODUCTIVITY_NEXT_PHASE);
  }
  return "";
}

void centered(const GfxRenderer& renderer, const Rect& box, int font, const char* label, bool ink = true) {
  constexpr auto BOLD = EpdFontFamily::BOLD;
  int width = renderer.getTextWidth(font, label, BOLD);
  if (width > box.width - 6) {
    font = SMALL_FONT_ID;
    width = renderer.getTextWidth(font, label, BOLD);
  }
  if (width <= box.width - 6) {
    renderer.drawText(font, box.x + (box.width - width) / 2, box.y + (box.height - renderer.getLineHeight(font)) / 2,
                      label, ink, BOLD);
  }
}

void arrow(const GfxRenderer& renderer, int x, int y, bool right, bool ink = true) {
  const int end = x + (right ? 5 : -5);
  const int start = x + (right ? -5 : 5);
  renderer.drawLine(start, y - 6, end, y, 2, ink);
  renderer.drawLine(end, y, start, y + 6, 2, ink);
}

void drawAction(const GfxRenderer& renderer, const Rect& box, const char* label, bool primary, bool focused) {
  if (primary) {
    renderer.fillRect(box.x, box.y, box.width, box.height);
    if (focused) renderer.drawRect(box.x + 4, box.y + 4, box.width - 8, box.height - 8, 2, false);
  } else {
    renderer.drawRect(box.x, box.y, box.width, box.height, focused ? 4 : 2, true);
  }
  centered(renderer, box, UI_12_FONT_ID, label, !primary);
}

void drawDigits(const GfxRenderer& renderer, const Rect& box, unsigned seconds) {
  constexpr int WIDTH_UNITS = 26;
  const int unitX = std::min(box.width / WIDTH_UNITS, box.height / 7);
  if (unitX < 1) return;
  const int unitY = std::min(box.height / 7, unitX * 5 / 4);
  int x = box.x + (box.width - WIDTH_UNITS * unitX) / 2;
  const int y = box.y + (box.height - 7 * unitY) / 2;
  const unsigned minutes = seconds / 60;
  const std::array<unsigned, 4> digits{minutes / 10, minutes % 10, (seconds % 60) / 10, seconds % 10};
  for (size_t i = 0; i < digits.size(); ++i) {
    if (i == 2) {
      renderer.fillRect(x, y + unitY * 2, unitX * 2, unitY);
      renderer.fillRect(x, y + unitY * 4, unitX * 2, unitY);
      x += 3 * unitX;
    }
    for (int row = 0; row < 7; ++row) {
      const auto bits = DIGITS[digits[i]][row];
      for (int col = 0; col < 5; ++col) {
        if (bits & (1u << (4 - col))) renderer.fillRect(x + col * unitX, y + row * unitY, unitX, unitY);
      }
    }
    x += 6 * unitX;
  }
}
}  // namespace

void PomodoroActivity::onEnter() {
  Activity::onEnter();
  const auto saved = productivity::loadPomodoroDurations();
  RenderLock lock;
  timer.applySettings(saved);
  redrawAt(millis());
}

void PomodoroActivity::redrawAt(uint32_t now) {
  shownSeconds = timer.secondsLeft(now);
  requestUpdate();
}

bool PomodoroActivity::canChangePhase() const {
  const auto state = timer.state();
  return state == PomodoroTimer::State::Ready || state == PomodoroTimer::State::Finished;
}

void PomodoroActivity::moveSelection(int direction) {
  RenderLock lock;
  const int count = editing ? PHASE_COUNT + 1 : static_cast<int>(Control::Count);
  const int current = editing ? settingsRow : static_cast<int>(selected);
  int next = (current + direction + count) % count;
  if (!editing && next == static_cast<int>(Control::Phases) && !canChangePhase()) {
    next = (next + direction + count) % count;
  }
  if (editing) {
    settingsRow = next;
  } else {
    selected = static_cast<Control>(next);
  }
  requestUpdate();
}

void PomodoroActivity::moveHorizontally(int direction, uint32_t now) {
  RenderLock lock;
  if (editing) {
    if (settingsRow >= PHASE_COUNT) return;
    int& minutes = draft.minutes[settingsRow];
    const int next = std::clamp(minutes + direction, PomodoroDurations::MIN_MINUTES, PomodoroDurations::MAX_MINUTES);
    if (minutes == next) return;
    minutes = next;
    saveFailed = false;
  } else if (selected == Control::Phases && canChangePhase()) {
    timer.movePhase(direction);
  } else if (selected == Control::Skip || selected == Control::Restart) {
    const auto next = direction < 0 ? Control::Skip : Control::Restart;
    if (next == selected) return;
    selected = next;
  } else {
    return;
  }
  redrawAt(now);
}

void PomodoroActivity::confirm(uint32_t now) {
  RenderLock lock;
  timer.update(now);
  if (editing) {
    if (settingsRow < PHASE_COUNT) {
      settingsRow = PHASE_COUNT;
    } else if (draft != timer.settings() && !productivity::savePomodoroDurations(draft)) {
      saveFailed = true;
    } else {
      timer.applySettings(draft);
      editing = false;
    }
    redrawAt(now);
    return;
  }

  switch (selected) {
    case Control::Phases:
      selected = Control::Primary;
      break;
    case Control::Primary:
      timer.activate(now);
      break;
    case Control::Skip:
      timer.movePhase(1);
      selected = Control::Primary;
      break;
    case Control::Restart:
      timer.restart();
      selected = Control::Primary;
      break;
    case Control::Settings:
      draft = timer.settings();
      settingsRow = 0;
      saveFailed = false;
      editing = true;
      break;
    case Control::Count:
      break;
  }
  redrawAt(now);
}

void PomodoroActivity::loop() {
  if (mappedInput.wasReleased(Button::Back)) {
    if (!editing) {
      finish();
    } else {
      RenderLock lock;
      editing = false;
      requestUpdate();
    }
    return;
  }

  const uint32_t now = millis();
  bool completed = false;
  if (timer.state() == PomodoroTimer::State::Running && timer.secondsLeft(now) != shownSeconds) {
    RenderLock lock;
    completed = timer.update(now);
    shownSeconds = timer.secondsLeft(now);
    if (!editing || completed) requestUpdate();
  }
  if (mappedInput.wasReleased(Button::Confirm)) {
    if (!completed || editing || selected != Control::Primary) confirm(now);
    return;
  }
  navigation.onPressAndContinuous({Button::ScreenUp}, [this] { moveSelection(-1); });
  navigation.onPressAndContinuous({Button::ScreenDown}, [this] { moveSelection(1); });
  navigation.onPressAndContinuous({Button::ScreenLeft}, [this, now] { moveHorizontally(-1, now); });
  navigation.onPressAndContinuous({Button::ScreenRight}, [this, now] { moveHorizontally(1, now); });
}

void PomodoroActivity::render(RenderLock&&) {
  const auto view = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const bool compact = view.height < 600;
  const int headerHeight = compact ? 42 : 64;
  const int margin = compact ? 10 : 14;
  renderer.clearScreen();
  renderer.fillRect(view.x, view.y, view.width, headerHeight);
  arrow(renderer, view.x + margin + 7, view.y + headerHeight / 2, false, false);
  renderer.drawText(UI_12_FONT_ID, view.x + margin + 25,
                    view.y + (headerHeight - renderer.getLineHeight(UI_12_FONT_ID)) / 2,
                    editing ? tr(STR_SETTINGS_TITLE) : tr(STR_POMODORO_TITLE), false, EpdFontFamily::BOLD);

  const Rect body{view.x + margin, view.y + headerHeight + margin, view.width - 2 * margin,
                  view.height - headerHeight - 2 * margin};
  if (editing) {
    drawSettings(body, compact);
  } else {
    drawTimer(body, compact);
  }

  const bool horizontal = editing ? settingsRow < PHASE_COUNT
                                  : selected == Control::Skip || selected == Control::Restart ||
                                        (selected == Control::Phases && canChangePhase());
  const auto hints = mappedInput.mapDirectionalLabels(tr(STR_BACK), tr(STR_SELECT), horizontal ? "<" : "",
                                                      horizontal ? ">" : "", tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, hints.btn1, hints.btn2, hints.btn3, hints.btn4);
  renderer.displayBuffer(firstFrame ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  firstFrame = false;
}

void PomodoroActivity::drawTimer(const Rect& body, bool compact) const {
  const int gap = compact ? 6 : 11;
  const int railHeight = compact ? 44 : 69;
  const int buttonHeight = compact ? 36 : 59;
  const int actionsTop = body.y + body.height - 3 * buttonHeight - 2 * gap;
  const int cardTop = body.y + railHeight + gap;
  const Rect card{body.x, cardTop, body.width, actionsTop - gap - cardTop};
  const auto current = timer.step();

  // Keep the phase rail distinct from the selected control's outline.
  const int arrowWidth = compact ? 38 : 46;
  const int pillWidth = (body.width - 2 * arrowWidth) / 2;
  const Rect active{body.x + arrowWidth, body.y, pillWidth, railHeight};
  const Rect upcoming{active.x + active.width, body.y, body.width - 2 * arrowWidth - active.width, railHeight};
  renderer.drawRect(body.x, body.y, body.width, railHeight, selected == Control::Phases ? 4 : 2, true);
  renderer.fillRect(active.x, active.y, active.width, active.height);
  renderer.drawLine(upcoming.x + upcoming.width, body.y, upcoming.x + upcoming.width, body.y + railHeight - 1);
  if (canChangePhase()) {
    arrow(renderer, body.x + arrowWidth / 2, body.y + railHeight / 2, false);
    arrow(renderer, body.x + body.width - arrowWidth / 2, body.y + railHeight / 2, true);
  }
  const auto phaseCard = [&](const Rect& box, PomodoroTimer::Step step, int minutes, bool ink) {
    char label[64];
    char time[20];
    snprintf(label, sizeof(label), "%d  %s", step.session, phaseLabel(step.phase));
    snprintf(time, sizeof(time), tr(STR_PRODUCTIVITY_MINUTES), minutes);
    const int half = box.height / 2;
    centered(renderer, Rect{box.x, box.y + 2, box.width, half - 2}, UI_10_FONT_ID, label, ink);
    centered(renderer, Rect{box.x, box.y + half - 1, box.width, half - 2}, UI_10_FONT_ID, time, ink);
  };
  phaseCard(active, current, timer.durationSeconds() / 60, false);
  const auto next = timer.step(1);
  phaseCard(upcoming, next, timer.settings()[next.phase], true);

  renderer.drawRect(card.x, card.y, card.width, card.height, 2, true);
  const int padding = compact ? 6 : 14;
  const int lightLine = renderer.getLineHeight(UI_10_FONT_ID);
  const int titleFont = compact ? UI_12_FONT_ID : NOTOSANS_18_FONT_ID;
  const int titleLine = renderer.getLineHeight(titleFont);
  const Rect phase{card.x + padding, card.y + padding, card.width - 2 * padding, titleLine};
  centered(renderer, phase, titleFont, phaseLabel(current.phase));
  char label[64];
  snprintf(label, sizeof(label), tr(STR_POMODORO_SESSION), current.session);
  centered(renderer, Rect{phase.x, phase.y + phase.height, phase.width, lightLine}, UI_10_FONT_ID, label);

  const int progressHeight = compact ? 9 : 16;
  const int countY = card.y + card.height - padding - lightLine;
  const int progressY = countY - padding - progressHeight;
  const int stateY = progressY - padding - lightLine;
  const int digitsY = phase.y + phase.height + lightLine + gap;
  drawDigits(renderer, Rect{phase.x, digitsY, phase.width, stateY - digitsY - gap}, shownSeconds);
  centered(renderer, Rect{phase.x, stateY, phase.width, lightLine}, UI_10_FONT_ID, stateLabel(timer.state()));

  renderer.drawRect(phase.x, progressY, phase.width, progressHeight, 2, true);
  const int total = timer.durationSeconds();
  const int fill = (phase.width - 8) * (total - static_cast<int>(shownSeconds)) / total;
  if (fill > 0) renderer.fillRect(phase.x + 4, progressY + 4, fill, progressHeight - 8);
  snprintf(label, sizeof(label), tr(STR_POMODORO_COMPLETED), timer.completedFocus());
  centered(renderer, Rect{phase.x, countY, phase.width, lightLine}, UI_10_FONT_ID, label);

  const Rect primary{body.x, actionsTop, body.width, buttonHeight};
  drawAction(renderer, primary, primaryLabel(timer.state()), true, selected == Control::Primary);
  const int splitY = primary.y + primary.height + gap;
  const int leftWidth = (body.width - gap) / 2;
  drawAction(renderer, Rect{body.x, splitY, leftWidth, buttonHeight}, tr(STR_POMODORO_SKIP), false,
             selected == Control::Skip);
  drawAction(renderer, Rect{body.x + leftWidth + gap, splitY, body.width - leftWidth - gap, buttonHeight},
             tr(STR_PRODUCTIVITY_RESET), false, selected == Control::Restart);
  drawAction(renderer, Rect{body.x, splitY + buttonHeight + gap, body.width, buttonHeight}, tr(STR_SETTINGS_TITLE),
             false, selected == Control::Settings);
}

void PomodoroActivity::drawSettings(const Rect& body, bool compact) const {
  const int gap = compact ? 8 : 14;
  const int rowHeight = compact ? 48 : 68;
  for (int row = 0; row < PHASE_COUNT; ++row) {
    const Rect box{body.x, body.y + row * (rowHeight + gap), body.width, rowHeight};
    renderer.drawRect(box.x, box.y, box.width, box.height, settingsRow == row ? 4 : 2, true);
    centered(renderer, Rect{box.x + 14, box.y, box.width / 2 - 20, box.height}, UI_12_FONT_ID,
             phaseLabel(static_cast<PomodoroPhase>(row)));
    char value[20];
    snprintf(value, sizeof(value), tr(STR_PRODUCTIVITY_MINUTES), draft.minutes[row]);
    const Rect valueBox{box.x + box.width / 2 + 26, box.y, box.width / 2 - 52, box.height};
    centered(renderer, valueBox, UI_12_FONT_ID, value);
    if (settingsRow == row) {
      arrow(renderer, valueBox.x - 9, box.y + box.height / 2, false);
      arrow(renderer, valueBox.x + valueBox.width + 9, box.y + box.height / 2, true);
    }
  }
  const Rect save{body.x, body.y + PHASE_COUNT * (rowHeight + gap), body.width, rowHeight};
  drawAction(renderer, save, tr(STR_POMODORO_SAVE), true, settingsRow == PHASE_COUNT);
  const int messageY = save.y + save.height + gap;
  const int messageHeight = renderer.getLineHeight(UI_10_FONT_ID);
  if (timer.state() == PomodoroTimer::State::Finished) {
    centered(renderer, Rect{body.x, messageY, body.width, messageHeight}, UI_10_FONT_ID,
             tr(STR_PRODUCTIVITY_TIMER_COMPLETE));
  }
  if (saveFailed) {
    const int y = messageY + (timer.state() == PomodoroTimer::State::Finished ? messageHeight : 0);
    centered(renderer, Rect{body.x, y, body.width, messageHeight}, UI_10_FONT_ID, tr(STR_PRODUCTIVITY_STORAGE_ERROR));
  }
}
