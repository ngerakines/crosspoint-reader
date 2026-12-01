#include "CharReaderConfig.h"

#include "CharReaderFeature.h"
#if CHARREADER_ENABLED

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <SbIndex.h>

#include <cstdlib>
#include <cstring>

void CharReaderConfig::parse(const char* text, size_t length) {
  size_t pos = 0;
  while (pos < length) {
    const char* line = text + pos;
    const char* nl = static_cast<const char*>(memchr(line, '\n', length - pos));
    size_t len = nl ? static_cast<size_t>(nl - line) : length - pos;
    pos += len + 1;
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) --len;
    const char* eq = static_cast<const char*>(memchr(line, '=', len));
    if (!eq) continue;
    const size_t keyLen = static_cast<size_t>(eq - line);
    const char* value = eq + 1;
    const size_t valueLen = len - keyLen - 1;
    if (keyLen == 6 && strncmp(line, "server", 6) == 0) {
      const size_t n = valueLen < sizeof(server) - 1 ? valueLen : sizeof(server) - 1;
      memcpy(server, value, n);
      server[n] = '\0';
    } else if (keyLen == 18 && strncmp(line, "full_refresh_every", 18) == 0) {
      char digits[8] = {};
      memcpy(digits, value, valueLen < sizeof(digits) - 1 ? valueLen : sizeof(digits) - 1);
      const long n = strtol(digits, nullptr, 10);
      if (n >= 1 && n <= 100) fullRefreshEvery = static_cast<uint8_t>(n);
    }
  }
}

void CharReaderConfig::load() {
  if (!Storage.exists(PATH)) return;
  std::string text;
  // Cold path: the config is a few short lines.
  if (!Storage.readFileToString("CHAR", PATH, 1024, text)) {
    LOG_ERR("CHAR", "config read failed");
    return;
  }
  parse(text.data(), text.size());
}

std::string CharReaderConfig::mostRecentPath() {
  std::string code = DEFAULT_CODE;
  std::string text;
  if (Storage.exists(INDEX_PATH) && Storage.readFileToString("CHAR", INDEX_PATH, INDEX_READ_CAP, text)) {
    auto index = makeUniqueNoThrow<sb::Index>();
    if (!index) {
      LOG_ERR("CHAR", "OOM: index (%u bytes)", static_cast<unsigned>(sizeof(sb::Index)));
    } else {
      sb::parseIndex(text.data(), text.size(), *index);
      if (index->count > 0) code = index->entries[0].code;
    }
  }
  return std::string(DIR) + "/" + code + ".sb";
}

#endif  // CHARREADER_ENABLED
