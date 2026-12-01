#include "SbDoc.h"

#include <cstring>

namespace sb {

namespace {

bool fail(Error* out, Error e) {
  if (out) *out = e;
  return false;
}

// Parses "Z|<digits>" or "V|<digits>"; false when the rest is not a number.
bool parseNumber(const char* s, size_t len, long& value) {
  if (len == 0 || len > 9) return false;
  value = 0;
  for (size_t i = 0; i < len; ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
    value = value * 10 + (s[i] - '0');
  }
  return true;
}

// The line [start, end) without a trailing CR.
size_t trimmedLength(const char* line, size_t len) { return (len > 0 && line[len - 1] == '\r') ? len - 1 : len; }

bool isTag(char c) { return c >= 'A' && c <= 'Z'; }

}  // namespace

bool validate(const char* data, size_t length, Error* error) {
  if (error) *error = Error::None;
  if (length > MAX_FILE_BYTES) return fail(error, Error::FileTooLarge);
  if (length > 0 && data[length - 1] == '\n') --length;
  size_t lines = 0;
  size_t pos = 0;
  bool sawEnd = false;
  long version = 0;
  while (pos <= length) {
    const char* line = data + pos;
    const char* nl = static_cast<const char*>(memchr(line, '\n', length - pos));
    const size_t raw = nl ? static_cast<size_t>(nl - line) : length - pos;
    const size_t len = trimmedLength(line, raw);
    if (sawEnd) return fail(error, Error::MissingEnd);
    if (len > MAX_LINE_BYTES) return fail(error, Error::LineTooLong);
    if (len == 0 || !isTag(line[0]) || (len > 1 && line[1] != '|')) return fail(error, Error::BadTag);
    if (lines == 0) {
      if (line[0] != 'V' || !parseNumber(line + 2, len < 2 ? 0 : len - 2, version)) {
        return fail(error, Error::MissingVersion);
      }
      if (version > FORMAT_VERSION) return fail(error, Error::UnsupportedVersion);
    }
    if (line[0] == 'Z') {
      long count = 0;
      if (!parseNumber(line + 2, len < 2 ? 0 : len - 2, count)) return fail(error, Error::MissingEnd);
      if (static_cast<size_t>(count) != lines) return fail(error, Error::WrongCount);
      sawEnd = true;
    }
    ++lines;
    if (lines > MAX_RECORDS) return fail(error, Error::TooManyRecords);
    if (!nl) break;
    pos += raw + 1;
  }
  if (!sawEnd) return fail(error, Error::MissingEnd);
  return true;
}

bool parse(char* buffer, size_t length, Doc& doc, Error* error) {
  doc.version = 0;
  doc.name = "";
  doc.subtitle = "";
  doc.recordCount = 0;
  doc.pageCount = 0;
  Error e = Error::None;
  if (!validate(buffer, length, &e)) return fail(error, e);
  if (error) *error = Error::None;

  size_t pos = 0;
  if (length > 0 && buffer[length - 1] == '\n') buffer[--length] = '\0';
  bool first = true;
  while (pos <= length) {
    char* line = buffer + pos;
    char* nl = static_cast<char*>(memchr(line, '\n', length - pos));
    const size_t raw = nl ? static_cast<size_t>(nl - line) : length - pos;
    const size_t len = trimmedLength(line, raw);
    line[len] = '\0';
    const char tag = line[0];

    if (first) {
      long version = 0;
      parseNumber(line + 2, len - 2, version);
      doc.version = static_cast<int>(version);
      first = false;
    } else if (tag != 'Z') {
      Record& rec = doc.records[doc.recordCount];
      rec = Record{};
      rec.tag = tag;
      if (len > 1) {
        // Unescape fields in place; the write cursor never passes the read cursor.
        char* out = line + 2;
        const char* in = line + 2;
        rec.field[rec.fieldCount++] = out;
        while (*in) {
          if (*in == '|') {
            *out++ = '\0';
            ++in;
            if (rec.fieldCount < MAX_FIELDS) rec.field[rec.fieldCount++] = out;
            continue;
          }
          if (*in == '\\') {
            const char next = in[1];
            if (next == '|' || next == '\\') {
              *out++ = next;
            } else if (next == 'n') {
              *out++ = '\n';
            } else {
              doc.recordCount = 0;
              return fail(error, Error::BadEscape);
            }
            in += 2;
            continue;
          }
          *out++ = *in++;
        }
        *out = '\0';
      }
      ++doc.recordCount;
    }
    if (!nl) break;
    pos += raw + 1;
  }

  if (doc.recordCount == 0 || doc.records[0].tag != 'T') {
    doc.recordCount = 0;
    return fail(error, Error::MissingTitle);
  }
  doc.name = doc.records[0].get(0);
  doc.subtitle = doc.records[0].get(1);
  for (uint16_t i = 1; i < doc.recordCount; ++i) {
    const Record& rec = doc.records[i];
    if (rec.tag == 'G') {
      if (doc.pageCount >= MAX_PAGES) {
        doc.recordCount = 0;
        doc.pageCount = 0;
        return fail(error, Error::TooManyPages);
      }
      Page& page = doc.pages[doc.pageCount++];
      page.title = rec.get(0);
      page.first = static_cast<uint16_t>(i + 1);
      page.count = 0;
    } else if (doc.pageCount > 0) {
      ++doc.pages[doc.pageCount - 1].count;
    } else if (rec.tag != 'X') {
      // Only trait lines may come between the title and the first page.
      doc.recordCount = 0;
      return fail(error, Error::NoPages);
    }
  }
  if (doc.pageCount == 0) {
    doc.recordCount = 0;
    return fail(error, Error::NoPages);
  }
  return true;
}

namespace {

// Unescapes one field of [in, end) into out (size bytes); returns the end of
// the field (the '|' or end).
const char* copyUnescaped(const char* in, const char* end, char* out, size_t size) {
  size_t n = 0;
  size_t charStart = 0;
  bool cutMidChar = false;
  bool full = false;
  while (in < end && *in != '|') {
    char c = *in++;
    if (c == '\\' && in < end) {
      const char next = *in++;
      c = next == 'n' ? '\n' : next;
    }
    const bool continuation = (static_cast<unsigned char>(c) & 0xC0) == 0x80;
    if (full) {
      // Dropping a continuation byte means the last kept character is incomplete.
      if (continuation && !cutMidChar) cutMidChar = true;
      continue;
    }
    if (n + 1 >= size) {
      full = true;
      cutMidChar = continuation;
      continue;
    }
    if (!continuation) charStart = n;
    out[n++] = c;
  }
  if (cutMidChar) n = charStart;
  if (size > 0) out[n] = '\0';
  return in;
}

}  // namespace

bool readTitle(const char* data, size_t length, char* name, size_t nameSize, char* subtitle, size_t subtitleSize) {
  const char* first = static_cast<const char*>(memchr(data, '\n', length));
  if (!first) return false;
  const char* line = first + 1;
  const char* end = data + length;
  const char* nl = static_cast<const char*>(memchr(line, '\n', static_cast<size_t>(end - line)));
  if (nl) end = nl;
  if (end > line && end[-1] == '\r') --end;
  if (end - line < 2 || line[0] != 'T' || line[1] != '|') return false;
  const char* p = copyUnescaped(line + 2, end, name, nameSize);
  if (p < end && *p == '|') ++p;
  copyUnescaped(p, end, subtitle, subtitleSize);
  return true;
}

const char* nextPageTitle(const Doc& doc, uint8_t pageIndex) {
  if (doc.pageCount == 0) return "";
  return doc.pages[(pageIndex + 1) % doc.pageCount].title;
}

const char* errorName(Error error) {
  switch (error) {
    case Error::None:
      return "none";
    case Error::FileTooLarge:
      return "file too large";
    case Error::LineTooLong:
      return "line too long";
    case Error::BadTag:
      return "bad tag";
    case Error::BadEscape:
      return "bad escape";
    case Error::MissingVersion:
      return "missing version";
    case Error::UnsupportedVersion:
      return "unsupported version";
    case Error::MissingTitle:
      return "missing title";
    case Error::NoPages:
      return "no pages";
    case Error::MissingEnd:
      return "missing end";
    case Error::WrongCount:
      return "wrong count";
    case Error::TooManyRecords:
      return "too many records";
    case Error::TooManyPages:
      return "too many pages";
  }
  return "unknown";
}

}  // namespace sb
