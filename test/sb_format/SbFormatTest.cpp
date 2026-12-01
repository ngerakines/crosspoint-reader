#include <gtest/gtest.h>

#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "SbDoc.h"
#include "SbIndex.h"

namespace {

// Parses text into a heap Doc; the returned buffer owns the parsed strings.
struct Parsed {
  std::string buffer;
  std::unique_ptr<sb::Doc> doc = std::make_unique<sb::Doc>();
  sb::Error error = sb::Error::None;
  bool ok = false;
};

std::unique_ptr<Parsed> parseText(std::string text) {
  auto p = std::make_unique<Parsed>();
  p->buffer = std::move(text);
  p->ok = sb::parse(p->buffer.data(), p->buffer.size(), *p->doc, &p->error);
  return p;
}

bool readGolden(std::string& out) {
  std::ifstream in(SB_GOLDEN_FILE, std::ios::binary);
  if (!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  out = ss.str();
  return true;
}

const char* kMinimal = "V|1\nT|A|B\nG|CORE\nH|Heading\nZ|4\n";

}  // namespace

TEST(SbFormat, GoldenFileParsesIntoFivePages) {
  std::string text;
  if (!readGolden(text)) GTEST_SKIP() << "no golden file at " << SB_GOLDEN_FILE;
  ASSERT_TRUE(sb::validate(text.data(), text.size()));
  auto p = parseText(text);
  ASSERT_TRUE(p->ok) << sb::errorName(p->error);
  const sb::Doc& doc = *p->doc;
  EXPECT_EQ(doc.version, 1);
  EXPECT_STREQ(doc.name, "Soter Omoru");
  EXPECT_STREQ(doc.subtitle, "Kitsune Champion 10");
  ASSERT_EQ(doc.pageCount, 5);
  const char* titles[] = {"CORE", "SKILLS", "STRIKES", "ACTIONS", "FEATS"};
  for (int i = 0; i < 5; ++i) EXPECT_STREQ(doc.pages[i].title, titles[i]);

  // Page table: SKILLS holds 19 skill rows and the legend.
  const sb::Page& skills = doc.pages[1];
  EXPECT_EQ(skills.count, 20);
  EXPECT_EQ(doc.records[skills.first].tag, 'L');
  EXPECT_STREQ(doc.records[skills.first].get(1), "Acrobatics");
  EXPECT_EQ(doc.records[skills.first + skills.count - 1].tag, 'P');

  // The strike card fields survive with an apostrophe intact.
  const sb::Record& strike = doc.records[doc.pages[2].first];
  EXPECT_EQ(strike.tag, 'W');
  EXPECT_EQ(strike.fieldCount, 6);
  EXPECT_STREQ(strike.get(0), "Fiend's Hunger");
  EXPECT_STREQ(strike.get(4), "1d6+6 P, +1 negative");

  // Every record belongs to the X line or a page.
  size_t onPages = 0;
  for (int i = 0; i < doc.pageCount; ++i) onPages += doc.pages[i].count + 1;
  EXPECT_EQ(onPages + 2, doc.recordCount);  // + T and X
}

TEST(SbFormat, FooterLabelsWrapFromLastPageToFirst) {
  std::string text;
  if (!readGolden(text)) GTEST_SKIP() << "no golden file at " << SB_GOLDEN_FILE;
  auto p = parseText(text);
  ASSERT_TRUE(p->ok);
  EXPECT_STREQ(sb::nextPageTitle(*p->doc, 0), "SKILLS");
  EXPECT_STREQ(sb::nextPageTitle(*p->doc, 3), "FEATS");
  EXPECT_STREQ(sb::nextPageTitle(*p->doc, 4), "CORE");
  sb::Doc empty;
  EXPECT_STREQ(sb::nextPageTitle(empty, 0), "");
}

TEST(SbFormat, EscapesAreDecoded) {
  auto p = parseText("V|1\nT|A\\|B|C\\\\D\nG|CORE\nP|line one\\nline two|x\\|y\nZ|4\n");
  ASSERT_TRUE(p->ok) << sb::errorName(p->error);
  EXPECT_STREQ(p->doc->name, "A|B");
  EXPECT_STREQ(p->doc->subtitle, "C\\D");
  const sb::Record& r = p->doc->records[2];
  EXPECT_STREQ(r.get(0), "line one\nline two");
  EXPECT_STREQ(r.get(1), "x|y");
  EXPECT_STREQ(r.get(7), "");
}

TEST(SbFormat, BadEscapeIsRejected) {
  auto p = parseText("V|1\nT|A|B\nG|CORE\nP|bad\\x\nZ|4\n");
  EXPECT_FALSE(p->ok);
  EXPECT_EQ(p->error, sb::Error::BadEscape);
  EXPECT_EQ(p->doc->recordCount, 0);
}

TEST(SbFormat, MissingZIsTruncation) {
  const std::string text = "V|1\nT|A|B\nG|CORE\nH|x\n";
  sb::Error e;
  EXPECT_FALSE(sb::validate(text.data(), text.size(), &e));
  EXPECT_EQ(e, sb::Error::MissingEnd);
  auto p = parseText(text);
  EXPECT_FALSE(p->ok);
  EXPECT_EQ(p->error, sb::Error::MissingEnd);
}

TEST(SbFormat, WrongZCountIsTruncation) {
  const std::string text = "V|1\nT|A|B\nG|CORE\nZ|4\n";
  sb::Error e;
  EXPECT_FALSE(sb::validate(text.data(), text.size(), &e));
  EXPECT_EQ(e, sb::Error::WrongCount);
}

TEST(SbFormat, RecordsAfterZAreRejected) {
  const std::string text = "V|1\nT|A|B\nG|CORE\nZ|3\nH|late\n";
  sb::Error e;
  EXPECT_FALSE(sb::validate(text.data(), text.size(), &e));
  EXPECT_EQ(e, sb::Error::MissingEnd);
}

TEST(SbFormat, FinalLineEndingAndCrAreOptional) {
  auto p = parseText("V|1\r\nT|A|B\r\nG|CORE\r\nZ|3");
  ASSERT_TRUE(p->ok) << sb::errorName(p->error);
  EXPECT_STREQ(p->doc->subtitle, "B");
  EXPECT_STREQ(p->doc->pages[0].title, "CORE");
}

TEST(SbFormat, UnknownTagsAreKeptAndExtraFieldsIgnored) {
  auto p = parseText("V|1\nT|A|B\nG|CORE\nY|future|thing\nH|Heading|extra\nZ|5\n");
  ASSERT_TRUE(p->ok);
  const sb::Page& page = p->doc->pages[0];
  EXPECT_EQ(page.count, 2);
  EXPECT_EQ(p->doc->records[page.first].tag, 'Y');
  EXPECT_STREQ(p->doc->records[page.first + 1].get(0), "Heading");
}

TEST(SbFormat, FieldsPastTheLimitAreIgnored) {
  std::string line = "A";
  for (int i = 0; i < 14; ++i) line += "|f" + std::to_string(i);
  auto p = parseText("V|1\nT|A|B\nG|CORE\n" + line + "\nZ|4\n");
  ASSERT_TRUE(p->ok);
  const sb::Record& r = p->doc->records[2];
  EXPECT_EQ(r.fieldCount, sb::MAX_FIELDS);
  EXPECT_STREQ(r.get(11), "f11");
}

TEST(SbFormat, NewerVersionIsDeclined) {
  const std::string text = "V|2\nT|A|B\nG|CORE\nZ|3\n";
  sb::Error e;
  EXPECT_FALSE(sb::validate(text.data(), text.size(), &e));
  EXPECT_EQ(e, sb::Error::UnsupportedVersion);
}

TEST(SbFormat, StructureIsChecked) {
  EXPECT_EQ(parseText("T|A|B\nG|CORE\nZ|2\n")->error, sb::Error::MissingVersion);
  EXPECT_EQ(parseText("V|1\nG|CORE\nZ|2\n")->error, sb::Error::MissingTitle);
  EXPECT_EQ(parseText("V|1\nT|A|B\nX|Medium\nZ|3\n")->error, sb::Error::NoPages);
  EXPECT_EQ(parseText("V|1\nT|A|B\nH|x\nG|CORE\nZ|4\n")->error, sb::Error::NoPages);
  EXPECT_EQ(parseText("V|1\nT|A|B\nlower\nG|C\nZ|4\n")->error, sb::Error::BadTag);
  EXPECT_TRUE(parseText(kMinimal)->ok);
}

TEST(SbFormat, OversizeLineIsRejected) {
  const std::string text = "V|1\nT|A|B\nG|CORE\nP|" + std::string(sb::MAX_LINE_BYTES, 'x') + "\nZ|4\n";
  sb::Error e;
  EXPECT_FALSE(sb::validate(text.data(), text.size(), &e));
  EXPECT_EQ(e, sb::Error::LineTooLong);
}

TEST(SbFormat, OversizeFileIsRejected) {
  std::string text = "V|1\nT|A|B\nG|CORE\n";
  size_t records = 3;
  while (text.size() <= sb::MAX_FILE_BYTES) {
    text += "P|" + std::string(400, 'x') + "\n";
    ++records;
  }
  text += "Z|" + std::to_string(records) + "\n";
  sb::Error e;
  EXPECT_FALSE(sb::validate(text.data(), text.size(), &e));
  EXPECT_EQ(e, sb::Error::FileTooLarge);
}

TEST(SbFormat, TooManyRecordsAndPagesAreRejected) {
  std::string text = "V|1\nT|A|B\nG|CORE\n";
  size_t records = 3;
  while (records < sb::MAX_RECORDS) {
    text += "F|x\n";
    ++records;
  }
  text += "Z|" + std::to_string(records) + "\n";
  sb::Error e;
  EXPECT_FALSE(sb::validate(text.data(), text.size(), &e));
  EXPECT_EQ(e, sb::Error::TooManyRecords);

  std::string pages = "V|1\nT|A|B\n";
  for (size_t i = 0; i <= sb::MAX_PAGES; ++i) pages += "G|P" + std::to_string(i) + "\n";
  pages += "Z|" + std::to_string(sb::MAX_PAGES + 3) + "\n";
  EXPECT_EQ(parseText(pages)->error, sb::Error::TooManyPages);
}

TEST(SbFormat, PageTableCoversEveryPage) {
  auto p = parseText("V|1\nT|A|B\nX|Medium\nG|ONE\nH|a\nH|b\nG|TWO\nG|THREE\nF|x|y|1|0\nZ|9\n");
  ASSERT_TRUE(p->ok) << sb::errorName(p->error);
  const sb::Doc& d = *p->doc;
  ASSERT_EQ(d.pageCount, 3);
  EXPECT_EQ(d.pages[0].count, 2);
  EXPECT_EQ(d.pages[1].count, 0);
  EXPECT_EQ(d.pages[2].count, 1);
  EXPECT_EQ(d.records[d.pages[2].first].tag, 'F');
  EXPECT_STREQ(sb::nextPageTitle(d, 2), "ONE");
}

TEST(SbFormat, ReadTitleWithoutParsing) {
  const std::string text = "V|1\nT|Pipe\\|Name|Kitsune Champion 10\nG|CORE\nZ|3\n";
  char name[32];
  char subtitle[32];
  ASSERT_TRUE(sb::readTitle(text.data(), text.size(), name, sizeof(name), subtitle, sizeof(subtitle)));
  EXPECT_STREQ(name, "Pipe|Name");
  EXPECT_STREQ(subtitle, "Kitsune Champion 10");
  char tiny[5];
  ASSERT_TRUE(sb::readTitle(text.data(), text.size(), tiny, sizeof(tiny), subtitle, sizeof(subtitle)));
  EXPECT_STREQ(tiny, "Pipe");
  const std::string accented = "V|1\nT|\xC3\xA9\xC3\xA9\xC3\xA9|x\nG|C\nZ|3\n";
  char five[6];  // room for two of the three two-byte characters
  ASSERT_TRUE(sb::readTitle(accented.data(), accented.size(), five, sizeof(five), subtitle, sizeof(subtitle)));
  EXPECT_STREQ(five, "\xC3\xA9\xC3\xA9");
  char four[4];  // room for one character and half of the next
  ASSERT_TRUE(sb::readTitle(accented.data(), accented.size(), four, sizeof(four), subtitle, sizeof(subtitle)));
  EXPECT_STREQ(four, "\xC3\xA9");
  const std::string bad = "V|1\nG|CORE\nZ|2\n";
  EXPECT_FALSE(sb::readTitle(bad.data(), bad.size(), name, sizeof(name), subtitle, sizeof(subtitle)));
}

TEST(SbIndex, RoundTrip) {
  sb::Index index;
  sb::IndexEntry soter;
  sb::copyField(soter.code, sizeof(soter.code), "481017");
  sb::copyField(soter.name, sizeof(soter.name), "Soter Omoru");
  sb::copyField(soter.classLevel, sizeof(soter.classLevel), "Champion 10");
  sb::copyField(soter.etag, sizeof(soter.etag), "\"sb1-5f0c2a9e41d7\"");
  soter.savedAt = 1795996800;
  sb::upsertEntry(index, soter);

  sb::IndexEntry odd;
  sb::copyField(odd.code, sizeof(odd.code), "123456");
  sb::copyField(odd.name, sizeof(odd.name), "Pipe|Back\\slash");
  sb::copyField(odd.classLevel, sizeof(odd.classLevel), "Fighter 1");
  sb::upsertEntry(index, odd);

  char out[1024];
  const size_t n = sb::writeIndex(index, out, sizeof(out));
  ASSERT_GT(n, 0u);
  EXPECT_EQ(std::string(out, n),
            "I|1\nC|123456|Pipe\\|Back\\\\slash|Fighter 1||0\n"
            "C|481017|Soter Omoru|Champion 10|\"sb1-5f0c2a9e41d7\"|1795996800\n");

  sb::Index back;
  sb::parseIndex(out, n, back);
  ASSERT_EQ(back.count, 2);
  EXPECT_STREQ(back.entries[0].name, "Pipe|Back\\slash");
  EXPECT_STREQ(back.entries[1].code, "481017");
  EXPECT_STREQ(back.entries[1].etag, "\"sb1-5f0c2a9e41d7\"");
  EXPECT_EQ(back.entries[1].savedAt, 1795996800u);
}

TEST(SbIndex, DocumentExampleParses) {
  const char* text = "I|1\nC|481017|Soter Omoru|Champion 10|\"sb1-5f0c2a9e41d7\"|1795996800\n";
  sb::Index index;
  sb::parseIndex(text, strlen(text), index);
  ASSERT_EQ(index.count, 1);
  const sb::IndexEntry* e = sb::findEntry(index, "481017");
  ASSERT_NE(e, nullptr);
  EXPECT_STREQ(e->classLevel, "Champion 10");
  EXPECT_EQ(sb::findEntry(index, "000000"), nullptr);
}

TEST(SbIndex, UpsertMovesToFrontAndDropsTheOldest) {
  sb::Index index;
  for (int i = 0; i < static_cast<int>(sb::MAX_INDEX_ENTRIES) + 3; ++i) {
    sb::IndexEntry e;
    snprintf(e.code, sizeof(e.code), "%06d", i);
    sb::upsertEntry(index, e);
  }
  ASSERT_EQ(index.count, sb::MAX_INDEX_ENTRIES);
  char newest[8];
  snprintf(newest, sizeof(newest), "%06d", static_cast<int>(sb::MAX_INDEX_ENTRIES) + 2);
  EXPECT_STREQ(index.entries[0].code, newest);
  EXPECT_EQ(sb::findEntry(index, "000000"), nullptr);

  sb::IndexEntry again;
  snprintf(again.code, sizeof(again.code), "%06d", 10);
  sb::copyField(again.name, sizeof(again.name), "Renamed");
  sb::upsertEntry(index, again);
  EXPECT_EQ(index.count, sb::MAX_INDEX_ENTRIES);
  EXPECT_STREQ(index.entries[0].name, "Renamed");
  int copies = 0;
  for (int i = 0; i < index.count; ++i) copies += strcmp(index.entries[i].code, "000010") == 0;
  EXPECT_EQ(copies, 1);
}

TEST(SbIndex, MalformedLinesAndDuplicatesAreSkipped) {
  const char* text =
      "I|1\nC|12345|short code|x|y|1\ngarbage\nC|222222|First|Wizard 1|\"e\"|5\n"
      "C|222222|Second|Wizard 2|\"f\"|6\nC|333333|Too few\n";
  sb::Index index;
  sb::parseIndex(text, strlen(text), index);
  ASSERT_EQ(index.count, 1);
  EXPECT_STREQ(index.entries[0].name, "First");
  sb::parseIndex(nullptr, 0, index);
  EXPECT_EQ(index.count, 0);
}

TEST(SbIndex, LongNamesTruncateAtACharacterBoundary) {
  std::string name;
  for (int i = 0; i < 40; ++i) name += "\xC3\xA9";  // é
  char dst[sb::INDEX_NAME_BYTES];
  sb::copyField(dst, sizeof(dst), name.c_str());
  const size_t n = strlen(dst);
  EXPECT_LT(n, sizeof(dst));
  EXPECT_EQ(n % 2, 0u);
}

TEST(SbIndex, WriteFailsWhenItDoesNotFit) {
  sb::Index index;
  sb::IndexEntry e;
  sb::copyField(e.code, sizeof(e.code), "481017");
  sb::upsertEntry(index, e);
  char small[8];
  EXPECT_EQ(sb::writeIndex(index, small, sizeof(small)), 0u);
}
