#pragma once

#include <cstddef>
#include <cstdint>

// /charreader/index.txt: the saved characters, most recent first.
//   I|1
//   C|<code>|<name>|<class and level>|<ETag>|<saved, Unix seconds>
// Fields use the .sb escapes. Fixed-size storage, so no allocation.
namespace sb {

constexpr size_t MAX_INDEX_ENTRIES = 32;
constexpr size_t INDEX_CODE_BYTES = 7;
constexpr size_t INDEX_NAME_BYTES = 64;
constexpr size_t INDEX_CLASS_BYTES = 48;
constexpr size_t INDEX_ETAG_BYTES = 32;

struct IndexEntry {
  char code[INDEX_CODE_BYTES] = {};
  char name[INDEX_NAME_BYTES] = {};
  char classLevel[INDEX_CLASS_BYTES] = {};
  // As the server sent it, quotes included.
  char etag[INDEX_ETAG_BYTES] = {};
  uint32_t savedAt = 0;
};

struct Index {
  IndexEntry entries[MAX_INDEX_ENTRIES];
  uint8_t count = 0;
};

// Reads index text. Malformed and unknown lines are skipped, long fields are
// truncated at a UTF-8 boundary, and a missing or empty file gives an empty index.
void parseIndex(const char* text, size_t length, Index& out);

// Writes index text into out. Returns the length written, or 0 when it does not fit.
size_t writeIndex(const Index& index, char* out, size_t capacity);

// Entry for a code, or nullptr.
const IndexEntry* findEntry(const Index& index, const char* code);

// Puts entry first, replacing any entry with the same code; drops the oldest
// entry when the index is full.
void upsertEntry(Index& index, const IndexEntry& entry);

// Copies src into dst (capacity bytes), truncating at a UTF-8 boundary.
void copyField(char* dst, size_t capacity, const char* src);

}  // namespace sb
