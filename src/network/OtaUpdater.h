#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>

class OtaUpdater {
  std::string latestVersion;
  std::string otaUrl;
  std::array<uint8_t, 32> otaDigest{};
  size_t otaSize = 0;
  std::atomic<size_t> processedSize{0};
  std::atomic<size_t> totalSize{0};

 public:
  using ProgressCallback = void (*)(void* ctx);

  enum OtaUpdaterError {
    OK = 0,
    NO_UPDATE,
    HTTP_ERROR,
    JSON_PARSE_ERROR,
    UPDATE_OLDER_ERROR,
    INTERNAL_UPDATE_ERROR,
    OOM_ERROR,
    WRONG_DEVICE_ERROR,
    CLOCK_ERROR,
    BAD_DIGEST,
    SD_ERROR,
  };

  size_t getProcessedSize() const { return processedSize.load(); }
  size_t getTotalSize() const { return totalSize.load(); }

  bool isUpdateNewer() const;
  const std::string& getLatestVersion() const;
  OtaUpdaterError checkForUpdate();
  OtaUpdaterError installUpdate(ProgressCallback onProgress = nullptr, void* ctx = nullptr);
};
