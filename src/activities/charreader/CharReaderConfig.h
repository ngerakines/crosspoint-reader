#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// /charreader/config.txt: one key=value per line, each optional.
//   server=http://192.168.1.50:8000   (a development server)
//   full_refresh_every=8
struct CharReaderConfig {
  static constexpr const char* DIR = "/charreader";
  static constexpr const char* PATH = "/charreader/config.txt";
  static constexpr const char* INDEX_PATH = "/charreader/index.txt";
  static constexpr uint8_t DEFAULT_FULL_REFRESH_EVERY = 8;
  // Opened when there is no index yet: the reference character.
  static constexpr const char* DEFAULT_CODE = "481017";
  // A full index (32 entries with escaped fields) stays under this.
  static constexpr size_t INDEX_READ_CAP = 8192;

  // The production server unless config.txt names another.
  char server[128] = "https://character-reader.ngerakines.me";
  uint8_t fullRefreshEvery = DEFAULT_FULL_REFRESH_EVERY;

  // Parses config text; unknown keys and bad values keep their defaults.
  void parse(const char* text, size_t length);
  // Reads PATH from the SD card; a missing file leaves the defaults.
  void load();

  // Path of the most recently saved character in INDEX_PATH, else DEFAULT_CODE's.
  static std::string mostRecentPath();
};
