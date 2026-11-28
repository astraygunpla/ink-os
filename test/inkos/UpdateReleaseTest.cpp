#include <cassert>
#include <cstring>
#include <string_view>

#include "InkOsVersion.h"
#include "ReleaseJsonParser.h"

int main() {
  assert(inkos::isNewerRelease("v1.0.1", "1.0.0"));
  assert(inkos::isNewerRelease("v2.0.0", "1.99.99"));
  assert(inkos::isNewerRelease("v4294967295.4294967295.4294967295", "1.0.0"));
  assert(inkos::isNewerRelease("v1.10.0", "1.9.0-DEV"));
  assert(!inkos::isNewerRelease("v1.0.0", "1.0.0"));
  assert(!inkos::isNewerRelease("v1.0.0", "1.0.1"));
  assert(!inkos::isNewerRelease("1.0.1", "1.0.0"));
  assert(!inkos::isNewerRelease("v1.0.1-rc1", "1.0.0"));
  assert(!inkos::isNewerRelease("v1.0.01", "1.0.0"));
  assert(!inkos::isNewerRelease("v1.0.429496729600", "1.0.0"));
  assert(!inkos::isNewerRelease("v1.0.1.2", "1.0.0"));

  assert(inkos::isFirmwareCdnUrl("https://release-assets.githubusercontent.com:443/github-production-release-asset"));
  assert(inkos::isFirmwareCdnUrl("https://objects.githubusercontent.com/path"));
  assert(!inkos::isFirmwareCdnUrl("http://release-assets.githubusercontent.com/path"));
  assert(!inkos::isFirmwareCdnUrl("https://release-assets.githubusercontent.com:444/path"));
  assert(!inkos::isFirmwareCdnUrl("https://release-assets.githubusercontent.com.example.com/path"));
  assert(!inkos::isFirmwareCdnUrl("https://release-assets.githubusercontent.com@other.example/path"));

  constexpr std::string_view reply = R"json(
    {
      "assets": [
        {"name":"other.bin","size":402,"digest":"sha256:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},
        {"name":"inkos-x4.bin","size":5757904,
         "browser_download_url":"https://github.com/astraygunpla/ink-os/releases/download/v1.0.1/inkos-x4.bin",
         "digest":"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"},
        {"name":"unrelated.bin","digest":"sha256:bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}
      ],
      "tag_name":"v1.0.1"
    }
  )json";
  ReleaseJsonParser parser;
  parser.setFirmwareAssetName(inkos::FIRMWARE_ASSET);
  for (const char& c : reply) parser.feed(&c, 1);
  assert(parser.foundTag() && parser.foundFirmware());
  assert(std::strcmp(parser.getTagName(), "v1.0.1") == 0);
  assert(parser.getFirmwareSize() == 5757904);
  assert(std::string_view(parser.getFirmwareDigest()) ==
         "sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");

  parser.reset();
  constexpr std::string_view maxTag = R"json({"tag_name":"v4294967295.4294967295.4294967295"})json";
  parser.feed(maxTag.data(), maxTag.size());
  assert(parser.foundTag() && std::strcmp(parser.getTagName(), "v4294967295.4294967295.4294967295") == 0);

  parser.reset();
  constexpr std::string_view invalid = R"json(
     {"tag_name":"v1.0.2","assets":[
       {"name":"inkos-x4.bin","digest":"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef00"}]}
  )json";
  parser.feed(invalid.data(), invalid.size());
  assert(parser.foundFirmware() && parser.getFirmwareDigest()[0] == '\0');
}
