#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace productivity {

using Day = int32_t;
constexpr Day INVALID_DAY = -1;

Day parseDay(std::string_view text);
void formatDay(Day day, char (&out)[11]);

struct AgendaEvent {
  Day day = INVALID_DAY;
  int16_t minute = -1;  // all-day
  char title[112] = {};
};

struct Agenda {
  static constexpr size_t MAX_EVENTS = 24;

  Day syncedDay = INVALID_DAY;
  uint8_t count = 0;
  bool partial = false;
  std::array<AgendaEvent, MAX_EVENTS> events = {};

  int add(const AgendaEvent& event);
};

class IcalReader {
 public:
  IcalReader(Agenda& output, Day today, int utcOffset, std::string_view zone);
  bool write(const uint8_t* data, size_t size);
  bool finish();

 private:
  enum class Frequency : uint8_t { None, Daily, Weekly, Monthly, Yearly, Unsupported };

  struct EventTime {
    Day day = INVALID_DAY;
    int16_t minute = -1;
    bool utc = false;
    bool supported = true;
  };

  struct Recurrence {
    Frequency frequency = Frequency::None;
    uint16_t interval = 1;
    uint32_t count = 0;
    EventTime until;
    uint8_t weekdays = 0;
  };

  struct Event {
    EventTime start;
    Recurrence recurrence;
    std::array<EventTime, 16> excluded = {};
    size_t excludedCount = 0;
    bool cancelled = false;
    uint64_t uid = 0;
    EventTime recurrenceId;
    bool override = false;
    char title[sizeof(AgendaEvent::title)] = {};
  };

  static constexpr size_t MAX_LINE = 768;
  static constexpr size_t MAX_BYTES = 2 * 1024 * 1024;
  Agenda& output;
  Day today;
  int utcOffset;
  std::string_view zone;
  std::array<char, MAX_LINE> line = {};
  size_t lineSize = 0;
  size_t bytes = 0;
  int depth = 0;
  int eventDepth = 0;
  bool newLine = true;
  bool longLine = false;
  bool sawCalendar = false;
  bool closedCalendar = false;
  bool malformed = false;
  struct OccurrenceKey {
    uint64_t uid = 0;
    int32_t stamp = 0;
    bool operator==(const OccurrenceKey&) const = default;
  };
  Event event;
  std::array<OccurrenceKey, Agenda::MAX_EVENTS> keys{};
  std::array<OccurrenceKey, 32> replaced{};
  size_t replacedCount = 0;

  void parseLine();
  EventTime parseTime(std::string_view value, std::string_view params);
  void parseRule(std::string_view value);
  void addEvent();
  EventTime localTime(EventTime time) const;
  OccurrenceKey keyFor(EventTime time) const;
  void rememberReplacement();
  void addOccurrence(EventTime time);
};

}  // namespace productivity
