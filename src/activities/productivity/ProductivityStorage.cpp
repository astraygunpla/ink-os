#include "ProductivityStorage.h"

#include <Arduino.h>
#include <BoardConfig.h>
#include <HalStorage.h>
#include <Memory.h>
#include <TrustedTime.h>
#include <WiFi.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_sntp.h>

#include <algorithm>
#include <charconv>
#include <ctime>
#include <string_view>

#include "PomodoroTimer.h"

namespace productivity {
namespace {
constexpr const char* LOG_TAG = "PRODUCTIVITY";
constexpr const char* DATA_DIR = "/.productivity";
constexpr const char* URL_PATH = "/.productivity/calendar.url";
constexpr const char* ZONE_PATH = "/.productivity/calendar-zone.txt";
constexpr const char* AGENDA_PATH = "/.productivity/agenda-v1.bin";
constexpr const char* HABITS_PATH = "/.productivity/habits.txt";
constexpr const char* HABIT_DAYS_DIR = "/.productivity/days";
constexpr const char* HABIT_DAY_PATH = "/.productivity/habit-day.txt";
constexpr const char* POMODORO_PATH = "/.productivity/pomodoro.txt";
constexpr size_t MAX_URL = 1500;
constexpr unsigned long CLOCK_LIMIT_MS = 10000;
constexpr unsigned long REQUEST_LIMIT_MS = 24000;
constexpr char CACHE_MAGIC[] = "X4AG1";

std::string_view trimmed(std::string_view value) {
  constexpr std::string_view whitespace = " \t\r\n";
  const auto start = value.find_first_not_of(whitespace);
  if (start == value.npos) return {};
  return value.substr(start, value.find_last_not_of(whitespace) - start + 1);
}

bool isHttps(std::string_view url) {
  return url.starts_with("https://") && url.size() > 8 &&
         std::all_of(url.begin() + 8, url.end(), [](unsigned char c) { return c > 32 && c < 127; });
}

void loadZone(CalendarConfig& config) {
  std::string data;
  if (!Storage.readFileToString(LOG_TAG, ZONE_PATH, 110, data)) return;
  const auto lineEnd = data.find('\n');
  if (lineEnd == data.npos) return;
  const auto zone = trimmed(std::string_view(data).substr(0, lineEnd));
  const auto minutes = trimmed(std::string_view(data).substr(lineEnd + 1));
  if (zone.empty() || minutes.empty()) return;

  int offset = 0;
  const auto parsed = std::from_chars(minutes.data(), minutes.data() + minutes.size(), offset);
  if (parsed.ec != std::errc() || parsed.ptr != minutes.end() || offset < -720 || offset > 840) return;
  config.zone = zone;
  config.offsetMinutes = offset;
}

Day dayWithOffset(time_t now, int offsetMinutes) {
  return now >= 1735689600 ? static_cast<Day>((now + offsetMinutes * 60) / 86400) : INVALID_DAY;
}

std::string savedPath(const char* path) {
  if (Storage.exists(path)) return path;
  const auto backup = std::string(path) + ".bak";
  return Storage.exists(backup.c_str()) ? backup : std::string();
}

bool commitTemp(const char* path, const char* tmp) {
  const auto backup = std::string(path) + ".bak";
  if (Storage.exists(path)) {
    if (Storage.exists(backup.c_str()) && !Storage.remove(backup.c_str())) return false;
    if (!Storage.rename(path, backup.c_str())) return false;
  }
  if (!Storage.rename(tmp, path)) {
    if (Storage.exists(backup.c_str())) Storage.rename(backup.c_str(), path);
    return false;
  }
  if (Storage.exists(backup.c_str())) Storage.remove(backup.c_str());
  return true;
}

bool writeBytes(const char* path, const char* tmp, const void* bytes, size_t len, bool replace = true) {
  HalFile file;
  if (!Storage.openFileForWrite(LOG_TAG, tmp, file)) return false;
  const bool written = file.write(bytes, len) == len;
  const bool closed = file.close();
  if (written && closed) {
    if (replace && commitTemp(path, tmp)) return true;
    // FAT rename refuses an existing destination. A transient failed lookup
    // must never turn a supposedly new file into a replacement.
    if (!replace && !Storage.exists((std::string(path) + ".bak").c_str()) && Storage.rename(tmp, path)) return true;
  }
  Storage.remove(tmp);
  return false;
}

bool saveAgenda(const Agenda& agenda) {
  constexpr const char* tmp = "/.productivity/agenda-v1.tmp";
  HalFile file;
  if (!Storage.ensureDirectoryExists(DATA_DIR) || !Storage.openFileForWrite(LOG_TAG, tmp, file)) return false;
  const uint8_t partial = agenda.partial;
  const auto eventBytes = agenda.count * sizeof(AgendaEvent);
  const bool written = file.write(CACHE_MAGIC, sizeof(CACHE_MAGIC)) == sizeof(CACHE_MAGIC) &&
                       file.write(&agenda.syncedDay, sizeof(agenda.syncedDay)) == sizeof(agenda.syncedDay) &&
                       file.write(agenda.count) == 1 && file.write(partial) == 1 &&
                       file.write(agenda.events.data(), eventBytes) == eventBytes;
  const bool closed = file.close();
  if (written && closed && commitTemp(AGENDA_PATH, tmp)) return true;
  Storage.remove(tmp);
  return false;
}
}  // namespace

bool loadCalendarConfig(CalendarConfig& config) {
  std::string url;
  if (!Storage.readFileToString(LOG_TAG, URL_PATH, MAX_URL + 2, url)) return false;
  const auto clean = trimmed(url);
  if (clean.size() > MAX_URL || !isHttps(clean)) return false;
  config.url = clean;
  config.zone = "America/Sao_Paulo";
  config.offsetMinutes = -180;
  loadZone(config);
  return true;
}

bool loadAgenda(Agenda& agenda) {
  const auto path = savedPath(AGENDA_PATH);
  HalFile file;
  if (path.empty() || !Storage.openFileForRead(LOG_TAG, path, file)) return false;

  char magic[sizeof(CACHE_MAGIC)];
  Day day;
  if (file.read(magic, sizeof(magic)) != sizeof(magic) ||
      !std::equal(std::begin(magic), std::end(magic), std::begin(CACHE_MAGIC)) ||
      file.read(&day, sizeof(day)) != sizeof(day) || day < 0 || day > 84000)
    return false;
  const int count = file.read();
  const int partial = file.read();
  if (count < 0 || count > static_cast<int>(Agenda::MAX_EVENTS) || (partial != 0 && partial != 1)) return false;

  const int eventBytes = count * sizeof(AgendaEvent);
  if (eventBytes > 0 && file.read(agenda.events.data(), eventBytes) != eventBytes) return false;
  for (int i = 0; i < count; ++i) {
    const auto& event = agenda.events[i];
    if (event.day < day || event.day >= day + 30 || event.minute < -1 || event.minute >= 1440 ||
        event.title[sizeof(event.title) - 1] != '\0')
      return false;
  }
  agenda.syncedDay = day;
  agenda.count = count;
  agenda.partial = partial;
  return true;
}

CalendarSync::CalendarSync(const CalendarConfig& config) : config(config), started(millis()) {
  if (!trustedtime::syncedThisBoot()) trustedtime::startSync();
}

CalendarSync::~CalendarSync() { close(); }

void CalendarSync::close() {
  if (!http) return;
  esp_http_client_cleanup(http);
  http = nullptr;
}

esp_err_t CalendarSync::onHttpEvent(esp_http_client_event_t* event) {
  auto& sync = *static_cast<CalendarSync*>(event->user_data);
  if (event->event_id != HTTP_EVENT_ON_HEADER && event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
  if (sync.timedOut || !sync.accepted) return ESP_OK;
  sync.timedOut = millis() - sync.started >= REQUEST_LIMIT_MS;
  if (!sync.timedOut && event->event_id == HTTP_EVENT_ON_DATA &&
      esp_http_client_get_status_code(event->client) == 200) {
    sync.accepted = sync.reader->write(static_cast<const uint8_t*>(event->data), event->data_len);
  }
  if (sync.timedOut || !sync.accepted) {
    // Stop the socket; the HTTP client itself is still owned by poll().
    esp_http_client_close(event->client);
  }
  return ESP_OK;
}

std::optional<SyncResult> CalendarSync::poll() {
  if (WiFi.status() != WL_CONNECTED) return SyncResult::Network;
  if (!http) {
    if (!trustedtime::syncedThisBoot()) {
      if (millis() - started >= CLOCK_LIMIT_MS) return SyncResult::Clock;
      return std::nullopt;
    }
    agenda.syncedDay = dayWithOffset(time(nullptr), config.offsetMinutes);
    if (agenda.syncedDay == INVALID_DAY) return SyncResult::Clock;
    reader = makeUniqueNoThrow<IcalReader>(agenda, agenda.syncedDay, config.offsetMinutes, config.zone);
    // Reserve headroom for TLS records, handshake and write staging on the C3.
    if (!reader || ESP.getFreeHeap() < 54000 || ESP.getMaxAllocHeap() < 20000) return SyncResult::Memory;

    esp_http_client_config_t options{};
    options.url = config.url.c_str();
    options.crt_bundle_attach = esp_crt_bundle_attach;
    options.event_handler = onHttpEvent;
    options.user_data = this;
    options.is_async = true;
    options.max_redirection_count = 3;  // The pinned IDF rejects HTTPS downgrades.
    options.timeout_ms = 2000;
    options.buffer_size = 1024;
    options.buffer_size_tx = 2048;
    http = esp_http_client_init(&options);
    if (!http) return SyncResult::Memory;
    esp_http_client_set_header(http, "Accept", "text/calendar");
    started = millis();
  }

  if (millis() - started >= REQUEST_LIMIT_MS) return SyncResult::Network;
  const auto result = esp_http_client_perform(http);
  if (timedOut) return SyncResult::Network;
  if (!accepted) return SyncResult::InvalidCalendar;
  if (result == ESP_ERR_HTTP_EAGAIN) return std::nullopt;
  if (result != ESP_OK || esp_http_client_get_status_code(http) != 200 ||
      !esp_http_client_is_complete_data_received(http))
    return SyncResult::Network;
  close();
  if (!reader->finish()) return SyncResult::InvalidCalendar;
  reader.reset();
  return saveAgenda(agenda) ? SyncResult::Ok : SyncResult::SdError;
}

void releaseCalendarWifi() {
  esp_sntp_stop();
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    WiFi.mode(WIFI_OFF);
  }
}

bool loadHabits(HabitNames& habits, int& count, bool* existed) {
  count = 0;
  const auto path = savedPath(HABITS_PATH);
  if (existed) *existed = !path.empty();
  if (path.empty()) return Storage.ready();
  HalFile file;
  if (!Storage.openFileForRead(LOG_TAG, path, file) || file.size() > HABIT_LIMIT * (HABIT_NAME_LENGTH + 2))
    return false;

  const auto bytes = file.size();
  size_t length = 0;
  for (size_t index = 0; index < bytes; ++index) {
    const int c = file.read();
    if (c < 0 || count >= HABIT_LIMIT) return false;
    if (c == '\r') continue;
    if (c == '\n') {
      if (!length) return false;
      habits[count++][length] = '\0';
      length = 0;
    } else {
      if (length == HABIT_NAME_LENGTH || c < 32 || c == 127) return false;
      habits[count][length++] = static_cast<char>(c);
    }
  }
  if (length) habits[count++][length] = '\0';
  return true;
}

bool addHabit(const std::string& name) {
  const auto clean = trimmed(name);
  if (clean.empty() || clean.size() > HABIT_NAME_LENGTH ||
      !std::all_of(clean.begin(), clean.end(), [](unsigned char c) { return c >= 32 && c != 127; }) ||
      !Storage.ensureDirectoryExists(DATA_DIR))
    return false;

  auto habits = makeUniqueNoThrow<HabitNames>();
  int count = 0;
  bool existed = false;
  if (!habits || !loadHabits(*habits, count, &existed) || count >= HABIT_LIMIT) return false;
  std::string contents;
  contents.reserve((count + 1) * (HABIT_NAME_LENGTH + 1));
  for (int i = 0; i < count; ++i) {
    contents.append((*habits)[i].data()).push_back('\n');
  }
  contents.append(clean).push_back('\n');
  return writeBytes(HABITS_PATH, "/.productivity/habits.tmp", contents.data(), contents.size(), existed);
}

bool loadHabitMarks(Day day, uint8_t& marks, bool* existed) {
  char iso[11];
  formatDay(day, iso);
  const std::string path = std::string(HABIT_DAYS_DIR) + '/' + iso;
  marks = 0;
  const auto saved = savedPath(path.c_str());
  if (existed) *existed = !saved.empty();
  if (saved.empty()) return Storage.ready();
  HalFile file;
  if (!Storage.openFileForRead(LOG_TAG, saved, file)) return false;
  const int value = file.read();
  if (value < 0) return false;
  marks = value;
  return true;
}

bool saveHabitMarks(Day day, uint8_t marks, bool existed) {
  char iso[11];
  formatDay(day, iso);
  const std::string path = std::string(HABIT_DAYS_DIR) + '/' + iso;
  return Storage.ensureDirectoryExists(HABIT_DAYS_DIR) &&
         writeBytes(path.c_str(), "/.productivity/days/pending.tmp", &marks, sizeof(marks), existed);
}

Day lastHabitDay() {
  const auto saved = savedPath(HABIT_DAY_PATH);
  if (saved.empty()) return INVALID_DAY;
  char date[12];
  const auto size = Storage.readFileToBuffer(saved.c_str(), date, sizeof(date));
  return parseDay(trimmed(std::string_view(date, size)));
}

bool saveHabitDay(Day day) {
  char date[11];
  formatDay(day, date);
  return Storage.ensureDirectoryExists(DATA_DIR) &&
         writeBytes(HABIT_DAY_PATH, "/.productivity/habit-day.tmp", date, sizeof(date) - 1);
}

int homeClockOffsetMinutes() {
  CalendarConfig config;
  loadZone(config);
  return config.offsetMinutes;
}

Day currentDay() {
  if (!trustedtime::liveClockThisBoot()) return INVALID_DAY;
  const auto now = time(nullptr);
  if (BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3 ||
      BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3Uc8279) {
    std::tm local{};
    if (!localtime_r(&now, &local)) return INVALID_DAY;
    char date[11];
    if (!std::strftime(date, sizeof(date), "%Y-%m-%d", &local)) return INVALID_DAY;
    return parseDay(date);
  }
  return dayWithOffset(now, homeClockOffsetMinutes());
}

PomodoroDurations loadPomodoroDurations() {
  const auto load = [](const std::string& path) -> std::optional<PomodoroDurations> {
    std::string data;
    if (!Storage.exists(path.c_str()) || !Storage.readFileToString(LOG_TAG, path, 16, data)) return std::nullopt;

    PomodoroDurations durations;
    auto remaining = trimmed(data);
    for (int& minutes : durations.minutes) {
      if (remaining.empty()) return std::nullopt;
      const auto result = std::from_chars(remaining.data(), remaining.data() + remaining.size(), minutes);
      if (result.ec != std::errc()) return std::nullopt;
      remaining.remove_prefix(result.ptr - remaining.data());
      if (!remaining.empty() && remaining.front() != ' ') return std::nullopt;
      remaining = trimmed(remaining);
    }
    if (!remaining.empty() || !durations.valid()) return std::nullopt;
    return durations;
  };

  if (const auto current = load(POMODORO_PATH)) return *current;
  return load(std::string(POMODORO_PATH) + ".bak").value_or(PomodoroDurations{});
}

bool savePomodoroDurations(const PomodoroDurations& durations) {
  if (!durations.valid() || !Storage.ensureDirectoryExists(DATA_DIR)) return false;
  char text[16];
  const int length =
      snprintf(text, sizeof(text), "%d %d %d\n", durations.minutes[0], durations.minutes[1], durations.minutes[2]);
  return length > 0 && length < static_cast<int>(sizeof(text)) &&
         writeBytes(POMODORO_PATH, "/.productivity/pomodoro.tmp", text, length);
}

}  // namespace productivity
