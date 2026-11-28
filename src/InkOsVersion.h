#pragma once

#include <array>
#include <charconv>
#include <string_view>

namespace inkos {

inline constexpr char NAME[] = "InkOS";
inline constexpr char REPOSITORY[] = "astraygunpla/ink-os";
inline constexpr char FIRMWARE_ASSET[] = "inkos-x4.bin";

inline bool isFirmwareCdnUrl(std::string_view url) {
  return url.starts_with("https://release-assets.githubusercontent.com/") ||
         url.starts_with("https://release-assets.githubusercontent.com:443/") ||
         url.starts_with("https://objects.githubusercontent.com/") ||
         url.starts_with("https://objects.githubusercontent.com:443/");
}

inline bool parseVersion(std::string_view value, std::array<unsigned, 3>& version) {
  if (value.empty()) return false;
  for (size_t i = 0; i < version.size(); ++i) {
    const auto separator = value.find('.');
    if ((separator == value.npos) != (i + 1 == version.size())) return false;
    const auto part = value.substr(0, separator);
    if (part.empty() || (part.size() > 1 && part.front() == '0')) return false;
    const auto parsed = std::from_chars(part.data(), part.data() + part.size(), version[i]);
    if (parsed.ec != std::errc() || parsed.ptr != part.data() + part.size()) return false;
    if (separator != value.npos) value.remove_prefix(separator + 1);
  }
  return true;
}

inline bool isNewerRelease(std::string_view tag, std::string_view installed) {
  std::array<unsigned, 3> release{};
  std::array<unsigned, 3> current{};
  const auto buildSuffix = installed.find('-');
  return tag.starts_with('v') && parseVersion(tag.substr(1), release) &&
         parseVersion(installed.substr(0, buildSuffix), current) && release > current;
}

}  // namespace inkos
