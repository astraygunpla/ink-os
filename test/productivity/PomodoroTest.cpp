#include <cassert>
#include <cstdint>

#include "PomodoroTimer.h"

using productivity::PomodoroDurations;
using productivity::PomodoroPhase;
using productivity::PomodoroTimer;

int main() {
  PomodoroTimer timer;
  assert(timer.step().phase == PomodoroPhase::Focus && timer.step().session == 1);
  assert(timer.secondsLeft(0) == 25 * 60);
  timer.activate(2000);
  assert(timer.secondsLeft(3001) == 1499);
  timer.activate(3500);
  assert(timer.state() == PomodoroTimer::State::Paused && timer.secondsLeft(7000) == 1499);
  timer.activate(9000);
  assert(!timer.update(1507499));
  assert(timer.secondsLeft(1507499) == 1);
  assert(timer.update(1507500));
  assert(timer.state() == PomodoroTimer::State::Finished && timer.completedFocus() == 1);
  assert(!timer.update(1508500) && timer.completedFocus() == 1);
  timer.activate(1509000);
  assert(timer.step().phase == PomodoroPhase::ShortBreak && timer.secondsLeft(1509000) == 300);
  assert(timer.update(1809000) && timer.completedFocus() == 1);

  PomodoroTimer cycle;
  for (int session = 1; session <= PomodoroTimer::FOCUS_PER_CYCLE; ++session) {
    assert(cycle.step().phase == PomodoroPhase::Focus && cycle.step().session == session);
    cycle.movePhase(1);
    assert(cycle.step().phase ==
           (session == PomodoroTimer::FOCUS_PER_CYCLE ? PomodoroPhase::LongBreak : PomodoroPhase::ShortBreak));
    cycle.movePhase(1);
  }
  assert(cycle.step().session == 1 && cycle.completedFocus() == 0);
  cycle.movePhase(-1);
  assert(cycle.secondsLeft(0) == 15 * 60);
  cycle.restart();
  assert(cycle.state() == PomodoroTimer::State::Ready && cycle.step().phase == PomodoroPhase::LongBreak);

  PomodoroTimer rollover;
  PomodoroDurations durations;
  durations.minutes = {1, 2, 3};
  rollover.applySettings(durations);
  rollover.activate(UINT32_MAX - 499);
  assert(rollover.secondsLeft(500) == 59);
  durations.minutes = {8, 2, 3};
  rollover.applySettings(durations);
  assert(rollover.durationSeconds() == 60);
  assert(rollover.update(59500) && rollover.completedFocus() == 1);
  rollover.restart();
  assert(rollover.durationSeconds() == 480);
}
