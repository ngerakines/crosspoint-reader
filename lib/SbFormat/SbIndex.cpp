#include "SbIndex.h"

#include <cstdio>
#include <cstring>

namespace sb {

namespace {

constexpr size_t MAX_INDEX_FIELDS = 6;
constexpr size_t MAX_INDEX_LINE = 256;

// Splits one line into unescaped fields held in scratch; returns the field count.
size_t splitLine(const char* line, size_t len, char* scratch, size_t scratchSize, const char** fields) {
  size_t count = 0;
  size_t w = 0;
  fields[count++] = scratch;
  for (size_t i = 0; i < len && w + 1 < scratchSize; ++i) {
    const char c = line[i];
    if (c == '|') {
      scratch[w++] = '\0';
      if (count == MAX_INDEX_FIELDS) break;
      fields[count++] = scratch + w;
    } else if (c == '\\' && i + 1 < len) {
      const char next = line[++i];
      scratch[w++] = next == 'n' ? '\n' : next;
    } else {
      scratch[w++] = c;
    }
  }
  scratch[w] = '\0';
  return count;
}

bool allDigits(const char* s, size_t n) {
  if (strlen(s) != n) return false;
  for (size_t i = 0; i < n; ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
  }
  return true;
}

// Appends src escaped; false when it does not fit.
bool appendEscaped(char* out, size_t capacity, size_t& pos, const char* src) {
  for (const char* p = src; *p; ++p) {
    const bool escape = *p == '|' || *p == '\\' || *p == '\n';
    const size_t need = escape ? 2 : 1;
    if (pos + need >= capacity) return false;
    if (escape) {
      out[pos++] = '\\';
      out[pos++] = *p == '\n' ? 'n' : *p;
    } else {
      out[pos++] = *p;
    }
  }
  return true;
}

bool appendRaw(char* out, size_t capacity, size_t& pos, const char* src) {
  const size_t n = strlen(src);
  if (pos + n >= capacity) return false;
  memcpy(out + pos, src, n);
  pos += n;
  return true;
}

}  // namespace

void copyField(char* dst, size_t capacity, const char* src) {
  if (capacity == 0) return;
  size_t n = strlen(src);
  if (n >= capacity) {
    n = capacity - 1;
    // Step back over UTF-8 continuation bytes so a character is never split.
    while (n > 0 && (static_cast<unsigned char>(src[n]) & 0xC0) == 0x80) --n;
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

void parseIndex(const char* text, size_t length, Index& out) {
  out.count = 0;
  if (!text) return;
  char scratch[MAX_INDEX_LINE];
  const char* fields[MAX_INDEX_FIELDS] = {};
  size_t pos = 0;
  while (pos < length && out.count < MAX_INDEX_ENTRIES) {
    const char* line = text + pos;
    const char* nl = static_cast<const char*>(memchr(line, '\n', length - pos));
    size_t len = nl ? static_cast<size_t>(nl - line) : length - pos;
    pos += len + 1;
    if (len > 0 && line[len - 1] == '\r') --len;
    if (len < 2 || line[0] != 'C' || line[1] != '|') continue;
    const size_t n = splitLine(line + 2, len - 2, scratch, sizeof(scratch), fields);
    if (n < 5 || !allDigits(fields[0], 6)) continue;
    IndexEntry& e = out.entries[out.count];
    e = IndexEntry{};
    copyField(e.code, sizeof(e.code), fields[0]);
    copyField(e.name, sizeof(e.name), fields[1]);
    copyField(e.classLevel, sizeof(e.classLevel), fields[2]);
    copyField(e.etag, sizeof(e.etag), fields[3]);
    unsigned long saved = 0;
    if (sscanf(fields[4], "%lu", &saved) != 1) saved = 0;
    e.savedAt = static_cast<uint32_t>(saved);
    // e is not counted yet, so this finds only an earlier line for the same code.
    if (findEntry(out, e.code)) continue;
    ++out.count;
  }
}

size_t writeIndex(const Index& index, char* out, size_t capacity) {
  size_t pos = 0;
  if (!appendRaw(out, capacity, pos, "I|1\n")) return 0;
  for (uint8_t i = 0; i < index.count; ++i) {
    const IndexEntry& e = index.entries[i];
    char saved[16];
    snprintf(saved, sizeof(saved), "%lu", static_cast<unsigned long>(e.savedAt));
    if (!appendRaw(out, capacity, pos, "C|") || !appendEscaped(out, capacity, pos, e.code) ||
        !appendRaw(out, capacity, pos, "|") || !appendEscaped(out, capacity, pos, e.name) ||
        !appendRaw(out, capacity, pos, "|") || !appendEscaped(out, capacity, pos, e.classLevel) ||
        !appendRaw(out, capacity, pos, "|") || !appendEscaped(out, capacity, pos, e.etag) ||
        !appendRaw(out, capacity, pos, "|") || !appendRaw(out, capacity, pos, saved) ||
        !appendRaw(out, capacity, pos, "\n")) {
      return 0;
    }
  }
  out[pos] = '\0';
  return pos;
}

const IndexEntry* findEntry(const Index& index, const char* code) {
  for (uint8_t i = 0; i < index.count; ++i) {
    if (strcmp(index.entries[i].code, code) == 0) return &index.entries[i];
  }
  return nullptr;
}

void upsertEntry(Index& index, const IndexEntry& entry) {
  uint8_t existing = index.count;
  for (uint8_t i = 0; i < index.count; ++i) {
    if (strcmp(index.entries[i].code, entry.code) == 0) {
      existing = i;
      break;
    }
  }
  // Shift everything before the slot being reused (or the last slot) down by one.
  uint8_t last = existing;
  if (existing == index.count) {
    last = index.count < MAX_INDEX_ENTRIES ? index.count : MAX_INDEX_ENTRIES - 1;
    if (index.count < MAX_INDEX_ENTRIES) ++index.count;
  }
  for (uint8_t i = last; i > 0; --i) index.entries[i] = index.entries[i - 1];
  index.entries[0] = entry;
}

}  // namespace sb
