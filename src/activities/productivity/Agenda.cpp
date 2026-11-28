#include "Agenda.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace productivity {
namespace {
using namespace std::chrono;

int number(std::string_view value, int fallback = -1) {
  int result = 0;
  const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
  return parsed.ec == std::errc() && parsed.ptr == value.data() + value.size() ? result : fallback;
}

std::string_view take(std::string_view& value, char separator) {
  const auto pos = value.find(separator);
  const auto item = value.substr(0, pos);
  value.remove_prefix(pos == value.npos ? value.size() : pos + 1);
  return item;
}

sys_days dayPoint(Day day) { return sys_days{days{day}}; }

int weekdayIndex(Day day) { return weekday{dayPoint(day)}.iso_encoding() - 1; }

bool before(const AgendaEvent& lhs, const AgendaEvent& rhs) {
  return lhs.day < rhs.day || (lhs.day == rhs.day && lhs.minute < rhs.minute);
}

void decodeTitle(std::string_view value, char (&title)[sizeof(AgendaEvent::title)]) {
  size_t n = 0;
  for (size_t i = 0; i < value.size() && n + 1 < sizeof(title);) {
    auto byte = static_cast<unsigned char>(value[i++]);
    if (byte == '\\' && i < value.size()) {
      byte = static_cast<unsigned char>(value[i++]);
      if (byte == 'n' || byte == 'N') byte = ' ';
    }
    const size_t extra = byte >= 0xf0 ? 3 : byte >= 0xe0 ? 2 : byte >= 0xc2 ? 1 : 0;
    if (byte >= 0x80 && (extra == 0 || extra >= sizeof(title) - n - 1 || extra > value.size() - i)) break;
    if (byte >= 32 && byte != 127) {
      title[n++] = static_cast<char>(byte);
      for (size_t j = 0; j < extra; ++j) title[n++] = value[i++];
    }
  }
  title[n] = '\0';
}
}  // namespace

Day parseDay(std::string_view text) {
  const bool dashed = text.size() == 10 && text[4] == '-' && text[7] == '-';
  if (!dashed && text.size() != 8) return INVALID_DAY;
  const int y = number(text.substr(0, 4));
  const int m = number(text.substr(dashed ? 5 : 4, 2));
  const int d = number(text.substr(dashed ? 8 : 6, 2));
  if (y < 1970 || y > 2199 || m < 1 || d < 1) return INVALID_DAY;
  const auto date = year{y} / month{static_cast<unsigned>(m)} / day{static_cast<unsigned>(d)};
  return date.ok() ? static_cast<Day>(sys_days{date}.time_since_epoch().count()) : INVALID_DAY;
}

void formatDay(Day day, char (&out)[11]) {
  const auto date = year_month_day{dayPoint(day)};
  snprintf(out, sizeof(out), "%04d-%02u-%02u", int(date.year()), unsigned(date.month()), unsigned(date.day()));
}

int Agenda::add(const AgendaEvent& event) {
  auto last = events.begin() + count;
  const auto position = std::upper_bound(events.begin(), last, event, before);
  if (count == MAX_EVENTS) {
    partial = true;
    if (position == last) return -1;
    --last;
  } else {
    ++count;
  }
  std::move_backward(position, last, last + 1);
  *position = event;
  return static_cast<int>(position - events.begin());
}

IcalReader::IcalReader(Agenda& output, Day today, int utcOffset, std::string_view zone)
    : output(output), today(today), utcOffset(utcOffset), zone(zone) {}

bool IcalReader::write(const uint8_t* data, size_t size) {
  if (size > MAX_BYTES - bytes) return false;
  bytes += size;
  for (size_t i = 0; i < size; ++i) {
    const char ch = static_cast<char>(data[i]);
    if (ch == '\r') continue;
    if (newLine) {
      newLine = false;
      if (ch == ' ' || ch == '\t') continue;  // RFC 5545 line folding
      parseLine();
      lineSize = 0;
      longLine = false;
    }
    if (ch == '\n') {
      newLine = true;
    } else if (lineSize == MAX_LINE) {
      longLine = true;
    } else {
      line[lineSize++] = ch;
    }
  }
  return !malformed;
}

bool IcalReader::finish() {
  parseLine();
  return sawCalendar && closedCalendar && !malformed && depth == 0;
}

IcalReader::EventTime IcalReader::parseTime(std::string_view value, std::string_view params) {
  EventTime out;
  if (value.size() != 8 && value.size() != 15 && value.size() != 16) return out;
  out.day = parseDay(value.substr(0, 8));
  if (out.day == INVALID_DAY || value.size() == 8) return out;
  const int hours = number(value.substr(9, 2));
  const int minutes = number(value.substr(11, 2));
  const int seconds = number(value.substr(13, 2));
  if (value[8] != 'T' || hours < 0 || hours >= 24 || minutes < 0 || minutes >= 60 || seconds < 0 || seconds > 60 ||
      (value.size() == 16 && value.back() != 'Z')) {
    out.day = INVALID_DAY;
    return out;
  }
  out.minute = hours * 60 + minutes;
  out.utc = value.size() == 16;
  while (!params.empty()) {
    auto param = take(params, ';');
    if (!param.starts_with("TZID=")) continue;
    param.remove_prefix(5);
    if (param.size() >= 2 && param.front() == '"' && param.back() == '"') {
      param.remove_prefix(1);
      param.remove_suffix(1);
    }
    out.utc |= param == "UTC" || param == "Etc/UTC" || param == "GMT";
    out.supported = out.utc || param == zone;
  }
  return out;
}

void IcalReader::parseRule(std::string_view value) {
  auto& rule = event.recurrence;
  bool unsupported = false;
  while (!value.empty()) {
    auto part = take(value, ';');
    const auto key = take(part, '=');
    if (key == "FREQ") {
      if (part == "DAILY")
        rule.frequency = Frequency::Daily;
      else if (part == "WEEKLY")
        rule.frequency = Frequency::Weekly;
      else if (part == "MONTHLY")
        rule.frequency = Frequency::Monthly;
      else if (part == "YEARLY")
        rule.frequency = Frequency::Yearly;
      else
        unsupported = true;
    } else if (key == "INTERVAL") {
      const int interval = number(part);
      if (interval > 0 && interval <= UINT16_MAX)
        rule.interval = interval;
      else
        unsupported = true;
    } else if (key == "COUNT") {
      const int count = number(part);
      if (count > 0)
        rule.count = count;
      else
        unsupported = true;
    } else if (key == "UNTIL") {
      rule.until = parseTime(part, {});
      unsupported |= rule.until.day == INVALID_DAY;
    } else if (key == "BYDAY") {
      constexpr std::string_view days[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
      while (!part.empty()) {
        const auto weekdayName = take(part, ',');
        const auto match = std::find(std::begin(days), std::end(days), weekdayName);
        if (match == std::end(days))
          unsupported = true;
        else
          rule.weekdays |= 1u << (match - std::begin(days));
      }
    } else if (key != "WKST" || part != "MO") {
      unsupported = true;
    }
  }
  if (unsupported || rule.frequency == Frequency::None || (rule.weekdays && rule.frequency != Frequency::Weekly)) {
    rule.frequency = Frequency::Unsupported;
  }
}

void IcalReader::parseLine() {
  if (lineSize == 0 || malformed) return;
  std::string_view value(line.data(), lineSize);
  if (!sawCalendar && value.starts_with("\xef\xbb\xbf")) value.remove_prefix(3);
  auto field = take(value, ':');
  auto params = field;
  const auto key = take(params, ';');
  if (longLine) {
    if (eventDepth && (key == "RRULE" || key == "DTSTART" || key == "EXDATE")) output.partial = true;
    if (key != "SUMMARY") return;
  }
  if (key == "BEGIN") {
    if (depth == 0) {
      if (sawCalendar || value != "VCALENDAR") malformed = true;
      sawCalendar = true;
    }
    if (++depth == 2 && value == "VEVENT") {
      event = {};
      eventDepth = depth;
    }
    return;
  }
  if (key == "END") {
    if (depth == 0 || (depth == 1 && value != "VCALENDAR") || (depth == eventDepth && value != "VEVENT")) {
      malformed = true;
      return;
    }
    if (depth == 1) closedCalendar = true;
    if (depth-- == eventDepth) {
      addEvent();
      eventDepth = 0;
    }
    return;
  }
  if (depth == 0 || depth != eventDepth) return;
  if (key == "DTSTART")
    event.start = parseTime(value, params);
  else if (key == "SUMMARY")
    decodeTitle(value, event.title);
  else if (key == "RRULE")
    parseRule(value);
  else if (key == "EXDATE") {
    while (!value.empty() && event.excludedCount < event.excluded.size()) {
      event.excluded[event.excludedCount++] = parseTime(take(value, ','), params);
    }
    if (!value.empty()) output.partial = true;
  } else if (key == "STATUS")
    event.cancelled = value == "CANCELLED";
  else if (key == "RECURRENCE-ID") {
    event.override = true;
    event.recurrenceId = parseTime(value, params);
    if (params.find("RANGE=") != params.npos) output.partial = true;
  } else if (key == "UID") {
    event.uid = 14695981039346656037ULL;
    for (const unsigned char c : value) {
      event.uid = (event.uid ^ c) * 1099511628211ULL;
    }
  } else if (key == "RDATE") {
    output.partial = true;
  }
}

IcalReader::EventTime IcalReader::localTime(EventTime time) const {
  if (time.day == INVALID_DAY || !time.utc || time.minute < 0) return time;
  const int adjusted = time.minute + utcOffset;
  const int shift = adjusted < 0 ? -1 : adjusted >= 1440 ? 1 : 0;
  time.day += shift;
  time.minute = adjusted - shift * 1440;
  time.utc = false;
  return time;
}

IcalReader::OccurrenceKey IcalReader::keyFor(EventTime time) const {
  time = localTime(time);
  return {event.uid, time.day * 1441 + time.minute + 1};
}

void IcalReader::rememberReplacement() {
  if (!event.uid || event.recurrenceId.day == INVALID_DAY || !event.recurrenceId.supported) {
    output.partial = true;
    return;
  }
  const auto day = localTime(event.recurrenceId).day;
  if (day < today || day >= today + 30) return;
  const auto key = keyFor(event.recurrenceId);
  for (size_t i = 0; i < output.count; ++i) {
    if (keys[i] != key) continue;
    --output.count;
    std::move(output.events.begin() + i + 1, output.events.begin() + output.count + 1, output.events.begin() + i);
    std::move(keys.begin() + i + 1, keys.begin() + output.count + 1, keys.begin() + i);
    break;
  }
  if (replacedCount < replaced.size())
    replaced[replacedCount++] = key;
  else
    output.partial = true;
}

void IcalReader::addOccurrence(EventTime time) {
  const auto local = localTime(time);
  if (local.day < today || local.day >= today + 30) return;
  const auto key = keyFor(time);
  if (!event.override && event.uid &&
      std::find(replaced.begin(), replaced.begin() + replacedCount, key) != replaced.begin() + replacedCount)
    return;
  for (size_t i = 0; i < event.excludedCount; ++i) {
    const auto excluded = localTime(event.excluded[i]);
    if (excluded.supported && excluded.day == local.day && (excluded.minute < 0 || excluded.minute == local.minute))
      return;
  }
  AgendaEvent occurrence{local.day, local.minute, {}};
  memcpy(occurrence.title, event.title, sizeof(occurrence.title));
  const auto oldCount = output.count;
  const int position = output.add(occurrence);
  if (position < 0) return;
  if (oldCount < keys.size()) {
    std::move_backward(keys.begin() + position, keys.begin() + oldCount, keys.begin() + output.count);
  } else {
    std::move_backward(keys.begin() + position, keys.end() - 1, keys.end());
  }
  // An override is distinct from the old master occurrence even if it kept its start time.
  keys[position] = event.override ? OccurrenceKey{} : key;
}

void IcalReader::addEvent() {
  if (event.override) rememberReplacement();
  if (event.cancelled) return;
  if (event.start.day == INVALID_DAY || !event.start.supported) {
    output.partial = true;
    return;
  }
  const auto& start = event.start;
  const auto& rule = event.recurrence;
  if (rule.frequency == Frequency::Unsupported) output.partial = true;
  const Day end = today + 30;
  const auto until = localTime(rule.until);
  const int shift = localTime(start).day - start.day;
  addOccurrence(start);
  if (event.override || rule.frequency == Frequency::None || rule.frequency == Frequency::Unsupported) return;
  if (start.day + shift >= end) return;
  if (rule.count && start.day < today - 3660) {
    output.partial = true;
    return;
  }

  const auto startDate = year_month_day{dayPoint(start.day)};
  // Count-limited rules include DTSTART and need to count earlier occurrences.
  const Day first = rule.count ? start.day + 1 : std::max(start.day + 1, today - shift);
  uint32_t occurrenceCount = 1;
  for (Day day = first; day + shift < end; ++day) {
    EventTime occurrence = start;
    occurrence.day = day;
    const auto local = localTime(occurrence);
    if (rule.count && occurrenceCount >= rule.count) break;
    if (until.day != INVALID_DAY &&
        (local.day > until.day || (local.day == until.day && until.minute >= 0 && local.minute > until.minute)))
      break;
    const auto difference = day - start.day;
    bool matches = false;
    switch (rule.frequency) {
      case Frequency::Daily:
        matches = difference % rule.interval == 0;
        break;
      case Frequency::Weekly: {
        const int week = (difference + weekdayIndex(start.day)) / 7;
        const int mask = rule.weekdays ? rule.weekdays : (1 << weekdayIndex(start.day));
        matches = week % rule.interval == 0 && (mask & (1 << weekdayIndex(day)));
        break;
      }
      case Frequency::Monthly:
      case Frequency::Yearly: {
        const auto date = year_month_day{dayPoint(day)};
        const int deltaYear = int(date.year()) - int(startDate.year());
        const int deltaMonth = static_cast<int>(unsigned(date.month())) - static_cast<int>(unsigned(startDate.month()));
        matches = date.day() == startDate.day() &&
                  (rule.frequency == Frequency::Monthly ? (12 * deltaYear + deltaMonth) % rule.interval == 0
                                                        : deltaMonth == 0 && deltaYear % rule.interval == 0);
        break;
      }
      case Frequency::None:
      case Frequency::Unsupported:
        break;
    }
    if (matches) {
      ++occurrenceCount;
      addOccurrence(occurrence);
    }
  }
}

}  // namespace productivity
