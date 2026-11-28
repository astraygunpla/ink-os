#include <cassert>
#include <cstring>
#include <string>
#include <string_view>

#include "Agenda.h"

using productivity::Agenda;
using productivity::IcalReader;
using productivity::parseDay;

namespace {
bool read(Agenda& agenda, std::string_view input) {
  IcalReader reader(agenda, parseDay("2026-11-28"), -180, "America/Sao_Paulo");
  while (!input.empty()) {
    const auto chunk = input.substr(0, 7);
    if (!reader.write(reinterpret_cast<const uint8_t*>(chunk.data()), chunk.size())) return false;
    input.remove_prefix(chunk.size());
  }
  return reader.finish();
}
}  // namespace

int main() {
  assert(parseDay("2026-02-29") == productivity::INVALID_DAY);
  char iso[11];
  productivity::formatDay(parseDay("20240229"), iso);
  assert(std::strcmp(iso, "2024-02-29") == 0);

  Agenda agenda;
  assert(read(agenda,
              "BEGIN:VCALENDAR\r\n"
              "BEGIN:VEVENT\r\n"
              "DTSTART:20261129T010000Z\r\n"
              "SUMMARY:Reunião\\, com\r\n equipe\r\n"
              "END:VEVENT\r\n"
              "BEGIN:VEVENT\r\n"
              "DTSTART;VALUE=DATE:20261128\r\n"
              "SUMMARY:Feriado\r\n"
              "END:VEVENT\r\n"
              "BEGIN:VEVENT\r\n"
              "DTSTART;TZID=America/Sao_Paulo:20261123T120000\r\n"
              "RRULE:FREQ=WEEKLY;BYDAY=MO,SA;COUNT=4\r\n"
              "EXDATE;TZID=America/Sao_Paulo:20261128T120000\r\n"
              "SUMMARY:Repetição\r\n"
              "END:VEVENT\r\n"
              "BEGIN:VEVENT\r\n"
              "DTSTART:20261129T080000Z\r\n"
              "STATUS:CANCELLED\r\n"
              "END:VEVENT\r\n"
              "END:VCALENDAR"));
  assert(!agenda.partial);
  assert(agenda.count == 4);
  assert(agenda.events[0].day == parseDay("20261128") && agenda.events[0].minute == -1);
  assert(std::strcmp(agenda.events[0].title, "Feriado") == 0);
  assert(agenda.events[1].day == parseDay("20261128") && agenda.events[1].minute == 22 * 60);
  assert(std::strcmp(agenda.events[1].title, "Reunião, comequipe") == 0);
  assert(agenda.events[2].day == parseDay("20261130") && agenda.events[2].minute == 12 * 60);
  assert(agenda.events[3].day == parseDay("20261205"));

  Agenda empty;
  assert(read(empty, "BEGIN:VCALENDAR\nEND:VCALENDAR\n") && empty.count == 0);
  assert(!read(empty, "<html>Not a calendar</html>"));
  assert(!read(empty, "BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART:20261129\nEND:VCALENDAR\n"));

  Agenda partial;
  assert(read(partial,
              "BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART;TZID=Europe/Berlin:20261129T140000\n"
              "SUMMARY:Other zone\nEND:VEVENT\nEND:VCALENDAR\n"));
  assert(partial.partial && partial.count == 0);

  Agenda exceptions;
  assert(read(exceptions,
              "BEGIN:VCALENDAR\n"
              "BEGIN:VEVENT\nUID:series\nDTSTART:20261128T110000Z\n"
              "RRULE:FREQ=DAILY;COUNT=3\nSUMMARY:Original\nEND:VEVENT\n"
              "BEGIN:VEVENT\nUID:series\nRECURRENCE-ID:20261129T110000Z\nSTATUS:CANCELLED\nEND:VEVENT\n"
              "BEGIN:VEVENT\nUID:series\nRECURRENCE-ID:20261130T110000Z\n"
              "DTSTART:20261130T150000Z\nSUMMARY:Moved\nEND:VEVENT\n"
              "END:VCALENDAR\n"));
  assert(!exceptions.partial && exceptions.count == 2);
  assert(std::strcmp(exceptions.events[0].title, "Original") == 0);
  assert(std::strcmp(exceptions.events[1].title, "Moved") == 0 && exceptions.events[1].minute == 12 * 60);

  Agenda overrideFirst;
  assert(read(overrideFirst,
              "BEGIN:VCALENDAR\n"
              "BEGIN:VEVENT\nUID:series\nRECURRENCE-ID:20261128T110000Z\n"
              "DTSTART:20261128T110000Z\nSUMMARY:Renamed\nEND:VEVENT\n"
              "BEGIN:VEVENT\nUID:series\nDTSTART:20261128T110000Z\n"
              "RRULE:FREQ=DAILY;COUNT=2\nSUMMARY:Original\nEND:VEVENT\n"
              "END:VCALENDAR\n"));
  assert(!overrideFirst.partial && overrideFirst.count == 2);
  assert(std::strcmp(overrideFirst.events[0].title, "Renamed") == 0);
  assert(std::strcmp(overrideFirst.events[1].title, "Original") == 0);

  Agenda cutoff;
  assert(read(cutoff,
              "BEGIN:VCALENDAR\nBEGIN:VEVENT\n"
              "DTSTART;TZID=America/Sao_Paulo:20261128T220000\n"
              "RRULE:FREQ=DAILY;UNTIL=20261130T010000Z\n"
              "SUMMARY:Until Sunday evening\nEND:VEVENT\nEND:VCALENDAR\n"));
  assert(cutoff.count == 2 && cutoff.events[1].day == parseDay("20261129"));

  Agenda capped;
  std::string many = "BEGIN:VCALENDAR\n";
  for (int i = 0; i < 40; ++i) {
    many += "BEGIN:VEVENT\nDTSTART:20261130\nSUMMARY:Later\nEND:VEVENT\n";
  }
  many += "BEGIN:VEVENT\nDTSTART:20261128\nSUMMARY:First\nEND:VEVENT\nEND:VCALENDAR\n";
  assert(read(capped, many));
  assert(capped.partial && capped.count == Agenda::MAX_EVENTS);
  assert(std::strcmp(capped.events[0].title, "First") == 0);
}
