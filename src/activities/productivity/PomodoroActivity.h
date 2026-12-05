#pragma once

#include "PomodoroTimer.h"
#include "activities/Activity.h"
#include "util/ButtonNavigator.h"

struct Rect;

class PomodoroActivity final : public Activity {
 public:
  PomodoroActivity(GfxRenderer& renderer, MappedInputManager& input)
      : Activity("ProductivityPomodoro", renderer, input) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return timer.state() == productivity::PomodoroTimer::State::Running; }

 private:
  enum class Control { Phases, Primary, Skip, Restart, Settings, Count };

  productivity::PomodoroTimer timer;
  productivity::PomodoroDurations draft;
  ButtonNavigator navigation;
  Control selected = Control::Primary;
  int settingsRow = 0;
  unsigned shownSeconds = timer.secondsLeft(0);
  bool editing = false;
  bool saveFailed = false;
  bool firstFrame = true;

  bool canChangePhase() const;
  void moveSelection(int direction);
  void moveHorizontally(int direction, uint32_t now);
  void confirm(uint32_t now);
  void redrawAt(uint32_t now);
  void drawTimer(const Rect& body, bool compact) const;
  void drawSettings(const Rect& body, bool compact) const;
};
