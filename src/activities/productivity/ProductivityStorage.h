#pragma once

#include <esp_err.h>

#include <array>
#include <memory>
#include <optional>
#include <string>

#include "Agenda.h"

struct esp_http_client;
struct esp_http_client_event;

namespace productivity {

struct CalendarConfig {
  std::string url;
  std::string zone = "America/Sao_Paulo";
  int offsetMinutes = -180;
};

enum class SyncResult { Ok, Clock, Network, InvalidCalendar, SdError, Memory };

class CalendarSync {
 public:
  explicit CalendarSync(const CalendarConfig& config);
  ~CalendarSync();
  CalendarSync(const CalendarSync&) = delete;
  CalendarSync& operator=(const CalendarSync&) = delete;
  std::optional<SyncResult> poll();
  const Agenda& data() const { return agenda; }

 private:
  const CalendarConfig& config;
  Agenda agenda;
  std::unique_ptr<IcalReader> reader;
  esp_http_client* http = nullptr;
  unsigned long started;
  bool accepted = true;
  bool timedOut = false;

  static esp_err_t onHttpEvent(esp_http_client_event* event);
  void close();
};

bool loadCalendarConfig(CalendarConfig& config);
bool loadAgenda(Agenda& agenda);
void releaseCalendarWifi();

constexpr int HABIT_LIMIT = 8;
constexpr size_t HABIT_NAME_LENGTH = 40;
using HabitNames = std::array<std::array<char, HABIT_NAME_LENGTH + 1>, HABIT_LIMIT>;

bool loadHabits(HabitNames& habits, int& count, bool* existed = nullptr);
bool addHabit(const std::string& name);
bool loadHabitMarks(Day day, uint8_t& marks, bool* existed = nullptr);
bool saveHabitMarks(Day day, uint8_t marks, bool existed);
Day lastHabitDay();
bool saveHabitDay(Day day);
Day currentDay();
int homeClockOffsetMinutes();

struct PomodoroDurations;
PomodoroDurations loadPomodoroDurations();
bool savePomodoroDurations(const PomodoroDurations& durations);

}  // namespace productivity
