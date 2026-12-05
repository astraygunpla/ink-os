#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace productivity {

enum class PomodoroPhase : uint8_t { Focus, ShortBreak, LongBreak };

struct PomodoroDurations {
  static constexpr int MIN_MINUTES = 1;
  static constexpr int MAX_MINUTES = 90;
  std::array<int, 3> minutes{25, 5, 15};

  int operator[](PomodoroPhase phase) const { return minutes[static_cast<size_t>(phase)]; }
  bool operator==(const PomodoroDurations&) const = default;

  bool valid() const {
    return std::all_of(minutes.begin(), minutes.end(),
                       [](int minutes) { return minutes >= MIN_MINUTES && minutes <= MAX_MINUTES; });
  }
};

class PomodoroTimer {
 public:
  enum class State { Ready, Running, Paused, Finished };

  static constexpr int FOCUS_PER_CYCLE = 4;
  static constexpr int STEPS_PER_CYCLE = 2 * FOCUS_PER_CYCLE;

  struct Step {
    PomodoroPhase phase;
    int session;
  };

  Step step(int offset = 0) const {
    const int index = (phaseIndex + offset + STEPS_PER_CYCLE) % STEPS_PER_CYCLE;
    const auto phase = index % 2 == 0                 ? PomodoroPhase::Focus
                       : index == STEPS_PER_CYCLE - 1 ? PomodoroPhase::LongBreak
                                                      : PomodoroPhase::ShortBreak;
    return {phase, index / 2 + 1};
  }

  State state() const { return status; }
  int completedFocus() const { return completed; }
  const PomodoroDurations& settings() const { return durations; }
  int durationSeconds() const { return durationMs / 1000; }

  void applySettings(const PomodoroDurations& updated) {
    if (!updated.valid()) return;
    durations = updated;
    if (status == State::Ready) restart();
  }

  unsigned secondsLeft(uint32_t now) const { return (timeLeft(now) + 999) / 1000; }

  bool update(uint32_t now) {
    if (status != State::Running || timeLeft(now) > 0) return false;
    pendingMs = 0;
    status = State::Finished;
    if (step().phase == PomodoroPhase::Focus) ++completed;
    return true;
  }

  void activate(uint32_t now) {
    if (update(now)) return;
    if (status == State::Running) {
      pendingMs = timeLeft(now);
      status = State::Paused;
      return;
    }
    if (status == State::Finished) movePhase(1);
    started = now;
    status = State::Running;
  }

  void movePhase(int direction) {
    phaseIndex = (phaseIndex + direction + STEPS_PER_CYCLE) % STEPS_PER_CYCLE;
    restart();
  }

  void restart() {
    durationMs = static_cast<uint32_t>(durations[step().phase]) * MS_PER_MINUTE;
    pendingMs = durationMs;
    status = State::Ready;
  }

 private:
  static constexpr uint32_t MS_PER_MINUTE = 60000;

  PomodoroDurations durations;
  int phaseIndex = 0;
  int completed = 0;
  State status = State::Ready;
  uint32_t durationMs = 25 * MS_PER_MINUTE;
  uint32_t pendingMs = durationMs;
  uint32_t started = 0;

  uint32_t timeLeft(uint32_t now) const {
    if (status != State::Running) return pendingMs;
    const uint32_t elapsed = now - started;
    return elapsed < pendingMs ? pendingMs - elapsed : 0;
  }
};

}  // namespace productivity
