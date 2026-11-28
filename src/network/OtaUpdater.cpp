#include "OtaUpdater.h"

// Arduino must declare INADDR_NONE before the ESP-IDF HTTP headers include lwIP.
// clang-format off
#include <Arduino.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
// clang-format on

#include <HalStorage.h>
#include <Memory.h>
#include <ReleaseJsonParser.h>
#include <TrustedTime.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <string_view>

#include "FirmwareFlasher.h"
#include "InkOsVersion.h"

namespace {
constexpr char STAGING_DIR[] = "/.crosspoint";
constexpr char UPDATE_PATH[] = "/.crosspoint/inkos-update.part";
constexpr size_t MAX_RELEASE_JSON = 256 * 1024;
constexpr size_t HTTP_BUFFER = 1024;
constexpr int MAX_REDIRECT_URL = 2048;

bool syncClockForTls() {
  if (trustedtime::syncedThisBoot()) return true;
  trustedtime::startSync();
  const auto start = millis();
  do {
    delay(100);
    if (trustedtime::syncedThisBoot()) return true;
  } while (millis() - start < 10000);
  return false;
}

template <typename Sink>
bool streamGithub(const char* url, const char* accept, size_t maxBytes, unsigned long timeLimit, bool allowCdn,
                  Sink&& sink, int& status) {
  auto buffer = std::unique_ptr<char[]>(new (std::nothrow) char[allowCdn ? MAX_REDIRECT_URL : HTTP_BUFFER]);
  if (!buffer || ESP.getFreeHeap() < 54000 || ESP.getMaxAllocHeap() < 20000) return false;

  esp_http_client_config_t config{};
  config.url = url;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.disable_auto_redirect = true;
  config.timeout_ms = 10000;
  config.buffer_size = HTTP_BUFFER;
  config.buffer_size_tx = 2048;  // GitHub's signed CDN request path may be long.
  auto http = esp_http_client_init(&config);
  if (!http) return false;

  esp_http_client_set_header(http, "User-Agent", inkos::NAME);
  esp_http_client_set_header(http, "Accept", accept);
  const auto start = millis();
  bool complete = false;
  for (int hop = 0; hop <= 3 && millis() - start < timeLimit; ++hop) {
    if (esp_http_client_open(http, 0) != ESP_OK) break;
    const int64_t advertised = esp_http_client_fetch_headers(http);
    if (advertised < 0) break;
    status = esp_http_client_get_status_code(http);

    if (allowCdn && (status == 301 || status == 302 || status == 303 || status == 307 || status == 308)) {
      const bool redirected = esp_http_client_set_redirection(http) == ESP_OK &&
                              esp_http_client_get_url(http, buffer.get(), MAX_REDIRECT_URL) == ESP_OK &&
                              inkos::isFirmwareCdnUrl(buffer.get());
      esp_http_client_clear_response_buffer(http);
      esp_http_client_close(http);
      if (!redirected) break;
      continue;
    }
    if (status != 200 || static_cast<uint64_t>(advertised) > maxBytes) break;

    size_t received = 0;
    while (millis() - start < timeLimit) {
      const int len = esp_http_client_read(http, buffer.get(), HTTP_BUFFER);
      if (len <= 0) {
        complete = len == 0 && esp_http_client_is_complete_data_received(http);
        break;
      }
      const size_t bytes = len;
      if (bytes > maxBytes - received || !sink(reinterpret_cast<const uint8_t*>(buffer.get()), bytes)) break;
      received += bytes;
      if (advertised > 0 && received == static_cast<uint64_t>(advertised)) {
        complete = esp_http_client_is_complete_data_received(http);
        break;
      }
    }
    break;
  }
  esp_http_client_cleanup(http);
  return complete;
}

bool decodeDigest(std::string_view text, std::array<uint8_t, 32>& digest) {
  if (text.size() != 71 || !text.starts_with("sha256:")) return false;
  text.remove_prefix(7);
  for (size_t i = 0; i < digest.size(); ++i) {
    const auto part = text.substr(i * 2, 2);
    unsigned byte = 0;
    const auto parsed = std::from_chars(part.data(), part.data() + part.size(), byte, 16);
    if (parsed.ec != std::errc() || parsed.ptr != part.data() + part.size()) return false;
    digest[i] = byte;
  }
  return true;
}
}  // namespace

OtaUpdater::OtaUpdaterError OtaUpdater::checkForUpdate() {
  latestVersion.clear();
  otaUrl.clear();
  otaSize = 0;
  processedSize = 0;
  totalSize = 0;

  if (!syncClockForTls()) return CLOCK_ERROR;
  auto parser = makeUniqueNoThrow<ReleaseJsonParser>();
  if (!parser) return OOM_ERROR;
  parser->setFirmwareAssetName(inkos::FIRMWARE_ASSET);

  const auto url = std::string("https://api.github.com/repos/") + inkos::REPOSITORY + "/releases/latest";
  int status = 0;
  const bool fetched = streamGithub(
      url.c_str(), "application/vnd.github+json", MAX_RELEASE_JSON, 30000, false,
      [&](const uint8_t* data, size_t len) {
        parser->feed(reinterpret_cast<const char*>(data), len);
        return true;
      },
      status);
  if (!fetched) return status == 404 ? NO_UPDATE : HTTP_ERROR;
  if (!parser->foundTag()) return JSON_PARSE_ERROR;
  const std::string_view tag = parser->getTagName();
  std::array<unsigned, 3> version{};
  if (!tag.starts_with('v') || !inkos::parseVersion(tag.substr(1), version)) return JSON_PARSE_ERROR;
  if (!inkos::isNewerRelease(tag, CROSSPOINT_VERSION)) return NO_UPDATE;
  if (!parser->foundFirmware() || !parser->getFirmwareSize() || !decodeDigest(parser->getFirmwareDigest(), otaDigest))
    return JSON_PARSE_ERROR;

  const auto expected = std::string("https://github.com/") + inkos::REPOSITORY + "/releases/download/" +
                        std::string(tag) + '/' + inkos::FIRMWARE_ASSET;
  if (expected != parser->getFirmwareUrl()) return JSON_PARSE_ERROR;
  const auto* partition = esp_ota_get_next_update_partition(nullptr);
  if (!partition || parser->getFirmwareSize() > partition->size) return INTERNAL_UPDATE_ERROR;

  latestVersion = tag.substr(1);
  otaUrl = expected;
  otaSize = parser->getFirmwareSize();
  totalSize = otaSize * 3;
  return OK;
}

bool OtaUpdater::isUpdateNewer() const { return !otaUrl.empty(); }

const std::string& OtaUpdater::getLatestVersion() const { return latestVersion; }

OtaUpdater::OtaUpdaterError OtaUpdater::installUpdate(ProgressCallback onProgress, void* ctx) {
  if (!isUpdateNewer()) return UPDATE_OLDER_ERROR;

  HalFile file;
  if (!Storage.ensureDirectoryExists(STAGING_DIR) || !Storage.openFileForWrite("OTA", UPDATE_PATH, file))
    return SD_ERROR;

  // Progress covers download, flash write and flash readback.
  processedSize = 0;
  totalSize = otaSize * 3;
  int lastPct = -1;
  const auto report = [&] {
    const int pct = static_cast<int>(processedSize.load() * 100 / totalSize.load());
    if (onProgress && pct != lastPct) onProgress(ctx);
    lastPct = pct;
  };

  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  bool wrote = true;
  int status = 0;
  const bool fetched = streamGithub(
      otaUrl.c_str(), "application/octet-stream", otaSize, 300000, true,
      [&](const uint8_t* data, size_t len) {
        wrote = file.write(data, len) == len;
        if (!wrote) return false;
        mbedtls_sha256_update(&sha, data, len);
        processedSize += len;
        report();
        return true;
      },
      status);
  const bool closed = file.close();
  std::array<uint8_t, 32> downloadedDigest{};
  mbedtls_sha256_finish(&sha, downloadedDigest.data());
  mbedtls_sha256_free(&sha);

  OtaUpdaterError result = OK;
  if (!wrote || !closed)
    result = SD_ERROR;
  else if (!fetched)
    result = HTTP_ERROR;
  else if (processedSize != otaSize || downloadedDigest != otaDigest)
    result = BAD_DIGEST;
  else {
    struct FlashProgress {
      OtaUpdater& updater;
      decltype(report)& notify;
    } progress{*this, report};
    const firmware_flash::ExpectedImage expected{otaSize, otaDigest};
    const auto flash = firmware_flash::flashFromSdPath(
        UPDATE_PATH,
        [](size_t written, size_t, void* ctx) {
          auto& state = *static_cast<FlashProgress*>(ctx);
          state.updater.processedSize = state.updater.otaSize + written;
          state.notify();
        },
        &progress, false, &expected);
    if (flash == firmware_flash::Result::BAD_CHIP || flash == firmware_flash::Result::WRONG_BOARD) {
      result = WRONG_DEVICE_ERROR;
    } else if (flash == firmware_flash::Result::BAD_DIGEST || flash == firmware_flash::Result::BAD_SIZE) {
      result = BAD_DIGEST;
    } else if (flash != firmware_flash::Result::OK) {
      result = INTERNAL_UPDATE_ERROR;
    }
  }
  Storage.remove(UPDATE_PATH);
  return result;
}
