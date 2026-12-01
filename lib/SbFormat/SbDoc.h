#pragma once

#include <cstddef>
#include <cstdint>

#include "SbLayout.h"

// Character Reader's .sb device file: one drawing record per line, a tag letter
// and '|'-separated fields, framed by V|<version> and Z|<record count>.
// The parser never allocates: it splits and unescapes a caller-owned buffer in
// place and points the record table into it.
namespace sb {

struct Record {
  char tag = 0;
  uint8_t fieldCount = 0;
  // Into the parsed buffer. Fields past MAX_FIELDS are ignored.
  const char* field[MAX_FIELDS] = {};

  // Field i, or "" when the record is shorter.
  const char* get(size_t i) const { return i < fieldCount ? field[i] : ""; }
};

struct Page {
  const char* title = "";
  // records[first, first + count) excluding the G record itself.
  uint16_t first = 0;
  uint16_t count = 0;
};

enum class Error : uint8_t {
  None,
  FileTooLarge,
  LineTooLong,
  BadTag,
  BadEscape,
  MissingVersion,
  UnsupportedVersion,
  MissingTitle,
  NoPages,
  MissingEnd,
  WrongCount,
  TooManyRecords,
  TooManyPages,
};

// About 31 KiB on the ESP32 (600 records of 52 bytes); allocate it on the heap.
struct Doc {
  int version = 0;
  const char* name = "";
  const char* subtitle = "";
  // Every record between V and Z, unknown tags included; V and Z are not stored.
  Record records[MAX_RECORDS];
  uint16_t recordCount = 0;
  Page pages[MAX_PAGES];
  uint8_t pageCount = 0;
};

// Parses buffer[0, length) in place. The buffer must stay alive and unmodified
// while doc is in use. On failure doc is left empty and error says why.
bool parse(char* buffer, size_t length, Doc& doc, Error* error = nullptr);

// Checks framing, limits, and version without modifying data: the test a
// download must pass before it replaces the saved copy.
bool validate(const char* data, size_t length, Error* error = nullptr);

// Copies the T record's name and subtitle, unescaped and truncated at a UTF-8
// boundary, without modifying data. False when the second line is not a T record.
bool readTitle(const char* data, size_t length, char* name, size_t nameSize, char* subtitle, size_t subtitleSize);

// Title of the page shown after pageIndex, wrapping from the last to the first.
const char* nextPageTitle(const Doc& doc, uint8_t pageIndex);

// A short English name for an error, for logs.
const char* errorName(Error error);

}  // namespace sb
