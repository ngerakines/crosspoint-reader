#include "SbPageRenderer.h"

#include "CharReaderFeature.h"
#if CHARREADER_ENABLED

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <SbLayout.h>

#include <cctype>
#include <cstdio>
#include <cstring>

#include "fontIds.h"

namespace sb {

namespace {

using namespace layout;

// IBM Plex at the mockups' pixel sizes. Line heights: CAPS 19, 18 px 24,
// 20 px 27, 24 px 33, 30 px 38, 46 px 60. CHAR_46 holds digits and signs only.
constexpr int NAME_FONT = CHAR_30_FONT_ID;
constexpr int SUBTITLE_FONT = CHAR_18_FONT_ID;
constexpr int CAPS_FONT = CHAR_CAPS_FONT_ID;
constexpr int CHIP_FONT = CHAR_18_FONT_ID;
constexpr int ROW_FONT = CHAR_20_FONT_ID;
constexpr int TEXT_FONT = CHAR_18_FONT_ID;
constexpr int VALUE_FONT = CHAR_46_FONT_ID;
constexpr int VALUE_SUFFIX_FONT = CHAR_18_FONT_ID;
constexpr int BLACK_VALUE_FONT = CHAR_30_FONT_ID;
constexpr int PAIR_VALUE_FONT = CHAR_30_FONT_ID;
constexpr int SMALL_VALUE_FONT = CHAR_24_FONT_ID;
constexpr int CARD_TITLE_FONT = CHAR_20_FONT_ID;
constexpr int ATTACK_FONT = CHAR_24_FONT_ID;

constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr auto REGULAR = EpdFontFamily::REGULAR;

// ASCII upper case for small-caps labels; other bytes pass through. Truncation
// never splits a UTF-8 sequence.
void upper(const char* in, char* out, size_t size) {
  size_t i = 0;
  for (; in[i] && i + 1 < size; ++i) out[i] = static_cast<char>(toupper(static_cast<unsigned char>(in[i])));
  if (in[i]) {
    while (i > 0 && (static_cast<unsigned char>(in[i]) & 0xC0) == 0x80) --i;
  }
  out[i] = '\0';
}

void drawCaps(const GfxRenderer& r, int x, int y, const char* text, bool black = true) {
  char buf[96];
  upper(text, buf, sizeof(buf));
  r.drawText(CAPS_FONT, x, y, buf, black, BOLD);
}

void drawRight(const GfxRenderer& r, int font, int right, int y, const char* text, EpdFontFamily::Style style,
               bool black = true) {
  r.drawText(font, right - r.getTextWidth(font, text, style), y, text, black, style);
}

// y that centers a line of `font` in a band of height h starting at top.
int centered(const GfxRenderer& r, int font, int top, int h) { return top + (h - r.getLineHeight(font)) / 2; }

// Draws a stat value's leading number in VALUE_FONT, which has digits and
// signs only, and the rest (" ft") in VALUE_SUFFIX_FONT on the same baseline.
// A value that does not start with a number is drawn whole in NAME_FONT.
void drawStatValue(const GfxRenderer& r, int x, int y, const char* value) {
  constexpr size_t MAX_NUMBER = 15;
  size_t n = 0;
  while (value[n] && n < MAX_NUMBER) {
    const unsigned char c = static_cast<unsigned char>(value[n]);
    if (isdigit(c) || c == '+' || c == '-' || c == '/') {
      ++n;
    } else if (c == 0xE2 && value[n + 1] == '\x88' && value[n + 2] == '\x92' && n + 3 <= MAX_NUMBER) {
      n += 3;  // U+2212 MINUS SIGN
    } else {
      break;
    }
  }
  const int baseline = y + r.getFontAscenderSize(VALUE_FONT);
  if (n == 0) {
    r.drawText(NAME_FONT, x, baseline - r.getFontAscenderSize(NAME_FONT), value, true, BOLD);
    return;
  }
  char number[MAX_NUMBER + 1];
  memcpy(number, value, n);
  number[n] = '\0';
  r.drawText(VALUE_FONT, x, y, number, true, BOLD);
  if (value[n]) {
    r.drawText(VALUE_SUFFIX_FONT, x + r.getTextWidth(VALUE_FONT, number, BOLD),
               baseline - r.getFontAscenderSize(VALUE_SUFFIX_FONT), value + n, true, BOLD);
  }
}

void dottedRule(const GfxRenderer& r, int x1, int x2, int y) {
  for (int x = x1; x < x2; x += 3) r.fillRect(x, y, 1, 1, true);
}

void drawHeader(const GfxRenderer& r, const Doc& doc, const Page& page) {
  const int top = HEADER_TOP;
  r.drawText(NAME_FONT, MARGIN_X, top, r.truncatedText(NAME_FONT, doc.name, CONTENT_WIDTH - 120, BOLD).c_str(), true,
             BOLD);
  r.drawText(SUBTITLE_FONT, MARGIN_X, top + HEADER_NAME_HEIGHT, doc.subtitle, true, REGULAR);
  char title[64];
  upper(page.title, title, sizeof(title));
  drawRight(r, CHIP_FONT, RIGHT_EDGE, top + HEADER_NAME_HEIGHT, title, BOLD);
  r.fillRect(MARGIN_X, HEADER_RULE_Y, CONTENT_WIDTH, HEADER_RULE_THICKNESS, true);
}

void drawFooter(const GfxRenderer& r, const Doc& doc, uint8_t pageIndex) {
  r.fillRect(MARGIN_X, FOOTER_RULE_Y, CONTENT_WIDTH, FOOTER_RULE_THICKNESS, true);
  const int chipTop = FOOTER_CHIP_TOP;
  const int chipH = FOOTER_CHIP_HEIGHT;
  const int textY = centered(r, CHIP_FONT, chipTop, chipH);

  // Home chip: outlined.
  char home[32];
  upper(tr(STR_CHAR_HOME), home, sizeof(home));
  const int homeW = r.getTextWidth(CHIP_FONT, home, BOLD) + 24;
  r.drawRect(MARGIN_X, chipTop, homeW, chipH, 2, true);
  r.drawText(CHIP_FONT, MARGIN_X + 12, textY, home, true, BOLD);

  // Next chip: filled, names the page that follows (wrapping to the first).
  char next[64];
  upper(nextPageTitle(doc, pageIndex), next, sizeof(next));
  const int nextW = r.getTextWidth(CHIP_FONT, next, BOLD) + 24;
  r.fillRect(RIGHT_EDGE - nextW, chipTop, nextW, chipH, true);
  r.drawText(CHIP_FONT, RIGHT_EDGE - nextW + 12, textY, next, false, BOLD);

  // Page dots and "n / t", centered between the chips.
  char count[16];
  snprintf(count, sizeof(count), "%u / %u", static_cast<unsigned>(pageIndex + 1), static_cast<unsigned>(doc.pageCount));
  const int dots = doc.pageCount;
  const int dotsW = dots * FOOTER_DOT_SIZE + (dots - 1) * FOOTER_DOT_GAP;
  const int countW = r.getTextWidth(CHIP_FONT, count, BOLD);
  const int groupW = dotsW + 6 + countW;
  const int left = MARGIN_X + homeW;
  const int right = RIGHT_EDGE - nextW;
  if (groupW + 16 > right - left) {
    // Too many pages or a long next title: show only "n / t" when it fits.
    if (countW + 16 <= right - left)
      r.drawText(CHIP_FONT, left + (right - left - countW) / 2, textY, count, true, BOLD);
    return;
  }
  int x = left + (right - left - groupW) / 2;
  const int dotY = chipTop + (chipH - FOOTER_DOT_SIZE) / 2;
  for (int i = 0; i < dots; ++i) {
    if (i == pageIndex) {
      r.fillRect(x, dotY, FOOTER_DOT_SIZE, FOOTER_DOT_SIZE, true);
    } else {
      r.drawRect(x, dotY, FOOTER_DOT_SIZE, FOOTER_DOT_SIZE, 2, true);
    }
    x += FOOTER_DOT_SIZE + FOOTER_DOT_GAP;
  }
  r.drawText(CHIP_FONT, x + 6 - FOOTER_DOT_GAP, textY, count, true, BOLD);
}

int drawHeading(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  if (y + HEIGHT_HEADING > bottom) return -1;
  drawCaps(r, MARGIN_X, y + SECTION_GAP + 2, rec.get(0));
  return HEIGHT_HEADING;
}

// Draws up to TILES_PER_ROW consecutive tiles of rec's tag; returns records used.
// Returns the records used, or -1 when the row does not fit above bottom.
int drawTileRow(const GfxRenderer& r, const Doc& doc, const Page& page, uint16_t i, int y, int bottom, bool filled) {
  if (y + (filled ? HEIGHT_BLACK_TILE_ROW : HEIGHT_STAT_TILE_ROW) > bottom) return -1;
  const char tag = doc.records[page.first + i].tag;
  int n = 0;
  while (n < TILES_PER_ROW && i + n < page.count && doc.records[page.first + i + n].tag == tag) ++n;
  const int rowH = (filled ? HEIGHT_BLACK_TILE_ROW : HEIGHT_STAT_TILE_ROW) - SECTION_GAP;
  const int top = y + SECTION_GAP;
  const int tileW = (CONTENT_WIDTH - (TILES_PER_ROW - 1) * TILE_GAP) / TILES_PER_ROW;
  for (int k = 0; k < n; ++k) {
    const Record& rec = doc.records[page.first + i + k];
    const int x = MARGIN_X + k * (tileW + TILE_GAP);
    if (filled) {
      r.fillRect(x, top, tileW, rowH, true);
      r.drawText(TEXT_FONT, x + 10, top + 4, rec.get(0), false, REGULAR);
      r.drawText(BLACK_VALUE_FONT, x + 10, top + rowH - r.getLineHeight(BLACK_VALUE_FONT) - 4, rec.get(1), false, BOLD);
    } else {
      r.drawRect(x, top, tileW, rowH, 3, true);
      drawCaps(r, x + 10, top + 8, rec.get(0));
      drawStatValue(r, x + 10, top + rowH - r.getLineHeight(VALUE_FONT) - 2, rec.get(1));
    }
  }
  return n;
}

int drawTwoColumn(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  if (y + HEIGHT_TWO_COLUMN > bottom) return -1;
  const int top = y + SECTION_GAP;
  const int h = HEIGHT_TWO_COLUMN - SECTION_GAP;
  const int colW = (CONTENT_WIDTH - TILE_GAP) / 2;
  for (int c = 0; c < 2; ++c) {
    const int x = MARGIN_X + c * (colW + TILE_GAP);
    r.drawText(ROW_FONT, x, centered(r, ROW_FONT, top, h - 4), rec.get(c * 2), true, REGULAR);
    drawRight(r, PAIR_VALUE_FONT, x + colW, centered(r, PAIR_VALUE_FONT, top, h - 4), rec.get(c * 2 + 1), BOLD);
    r.fillRect(x, top + h - 2, colW, 2, true);
  }
  return HEIGHT_TWO_COLUMN;
}

int drawAttributes(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  if (y + HEIGHT_ATTRIBUTES > bottom) return -1;
  y += SECTION_GAP;
  const int h = HEIGHT_ATTRIBUTES - SECTION_GAP;
  r.drawRect(MARGIN_X, y, CONTENT_WIDTH, h, 2, true);
  const int cellW = CONTENT_WIDTH / 6;
  for (int c = 0; c < 6; ++c) {
    const int x = MARGIN_X + c * cellW;
    if (c > 0) r.fillRect(x, y, 2, h, true);
    const char* label = rec.get(c * 2);
    const char* value = rec.get(c * 2 + 1);
    r.drawText(CAPS_FONT, x + (cellW - r.getTextWidth(CAPS_FONT, label, BOLD)) / 2, y + 6, label, true, BOLD);
    r.drawText(SMALL_VALUE_FONT, x + (cellW - r.getTextWidth(SMALL_VALUE_FONT, value, BOLD)) / 2,
               y + h - r.getLineHeight(SMALL_VALUE_FONT) - 6, value, true, BOLD);
  }
  return HEIGHT_ATTRIBUTES;
}

// "Key value" with the value wrapped under itself; returns the height used.
int drawKeyValue(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  const char* key = rec.get(0);
  // R and D records carry several fields; show them as one value. Static
  // rather than on the stack: only the render task draws.
  static char value[MAX_LINE_BYTES + 1];
  size_t used = 0;
  value[0] = '\0';
  for (uint8_t f = 1; f < rec.fieldCount; ++f) {
    const int n = snprintf(value + used, sizeof(value) - used, f > 1 ? " %s" : "%s", rec.get(f));
    if (n < 0 || static_cast<size_t>(n) >= sizeof(value) - used) break;
    used += static_cast<size_t>(n);
  }
  const int keyW = r.getTextWidth(TEXT_FONT, key, BOLD) + 8;
  const int lineH = HEIGHT_KEY_VALUE_LINE;
  const int maxLines = (bottom - y) / lineH;
  if (maxLines <= 0) return -1;
  r.drawText(TEXT_FONT, MARGIN_X, y + (lineH - r.getLineHeight(TEXT_FONT)) / 2, key, true, BOLD);
  const auto lines = r.wrappedText(TEXT_FONT, value, CONTENT_WIDTH - keyW, maxLines, REGULAR);
  int height = 0;
  for (const auto& line : lines) {
    r.drawText(TEXT_FONT, MARGIN_X + keyW, y + height + (lineH - r.getLineHeight(TEXT_FONT)) / 2, line.c_str(), true,
               REGULAR);
    height += lineH;
  }
  return height > 0 ? height : lineH;
}

int drawSkill(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  const int h = HEIGHT_SKILL;
  if (y + h > bottom) return -1;
  const bool trained = rec.get(0)[0] != 'U';
  const auto style = trained ? BOLD : REGULAR;
  const int box = 22;
  const int boxY = y + (h - box) / 2;
  if (trained) {
    r.fillRect(MARGIN_X, boxY, box, box, true);
  } else {
    r.drawRect(MARGIN_X, boxY, box, box, 2, true);
  }
  const char* rank = rec.get(0);
  r.drawText(CAPS_FONT, MARGIN_X + (box - r.getTextWidth(CAPS_FONT, rank, BOLD)) / 2, centered(r, CAPS_FONT, boxY, box),
             rank, !trained, BOLD);
  r.drawText(ROW_FONT, MARGIN_X + box + 10, centered(r, ROW_FONT, y, h), rec.get(1), true, style);
  drawRight(r, ROW_FONT, RIGHT_EDGE, centered(r, ROW_FONT, y, h), rec.get(2), style);
  dottedRule(r, MARGIN_X, RIGHT_EDGE, y + h - 1);
  return h;
}

int drawStrike(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  const int top = y + SECTION_GAP;
  const int maxTraitLines = 3;
  const auto traits = r.wrappedText(CAPS_FONT, rec.get(5), CONTENT_WIDTH - 20, maxTraitLines, REGULAR);
  const int extra = traits.size() > 1 ? static_cast<int>(traits.size() - 1) * HEIGHT_STRIKE_TRAIT_LINE : 0;
  const int h = HEIGHT_STRIKE - SECTION_GAP + extra;
  if (top + h > bottom) return -1;
  r.drawRect(MARGIN_X, top, CONTENT_WIDTH, h, 3, true);
  const int barH = 30;
  r.fillRect(MARGIN_X, top, CONTENT_WIDTH, barH, true);
  r.drawText(CARD_TITLE_FONT, MARGIN_X + 10, centered(r, CARD_TITLE_FONT, top, barH),
             r.truncatedText(CARD_TITLE_FONT, rec.get(0), CONTENT_WIDTH - 20, BOLD).c_str(), false, BOLD);

  char attacks[48];
  snprintf(attacks, sizeof(attacks), "%s / %s / %s", rec.get(1), rec.get(2), rec.get(3));
  const int lineH = 30;
  int ly = top + barH + 2;
  r.drawText(TEXT_FONT, MARGIN_X + 10, centered(r, TEXT_FONT, ly, lineH), tr(STR_CHAR_ATTACK), true, REGULAR);
  drawRight(r, ATTACK_FONT, RIGHT_EDGE - 10, centered(r, ATTACK_FONT, ly, lineH), attacks, BOLD);
  ly += lineH;
  r.drawText(TEXT_FONT, MARGIN_X + 10, centered(r, TEXT_FONT, ly, 26), tr(STR_CHAR_DAMAGE), true, REGULAR);
  drawRight(r, ROW_FONT, RIGHT_EDGE - 10, centered(r, ROW_FONT, ly, 26), rec.get(4), BOLD);
  ly += 26;
  for (const auto& line : traits) {
    r.drawText(CAPS_FONT, MARGIN_X + 10, ly, line.c_str(), true, REGULAR);
    ly += HEIGHT_STRIKE_TRAIT_LINE;
  }
  return HEIGHT_STRIKE + extra;
}

int drawSpell(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  const int h = HEIGHT_SPELL;
  if (y + h > bottom) return -1;
  drawCaps(r, MARGIN_X, centered(r, CAPS_FONT, y, h), rec.get(0));
  const char* detail = rec.get(2);
  const int detailW = r.getTextWidth(CAPS_FONT, detail, BOLD);
  const int nameX = MARGIN_X + 74;
  r.drawText(ROW_FONT, nameX, centered(r, ROW_FONT, y, h),
             r.truncatedText(ROW_FONT, rec.get(1), RIGHT_EDGE - detailW - 10 - nameX, BOLD).c_str(), true, BOLD);
  drawRight(r, CAPS_FONT, RIGHT_EDGE, centered(r, CAPS_FONT, y, h), detail, BOLD);
  dottedRule(r, MARGIN_X, RIGHT_EDGE, y + h - 1);
  return h;
}

int drawAction(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  const int h = HEIGHT_ACTION;
  if (y + h > bottom) return -1;
  const char* cost = rec.get(0);
  const bool outlined = cost[0] == 'R' || cost[0] == 'F';
  char badge[8];
  snprintf(badge, sizeof(badge), outlined ? "%s" : "%sA", cost);
  const int bw = 34;
  const int bh = 22;
  const int by = y + (h - bh) / 2;
  if (outlined) {
    r.drawRect(MARGIN_X, by, bw, bh, 2, true);
  } else {
    r.fillRect(MARGIN_X, by, bw, bh, true);
  }
  r.drawText(CAPS_FONT, MARGIN_X + (bw - r.getTextWidth(CAPS_FONT, badge, BOLD)) / 2, centered(r, CAPS_FONT, by, bh),
             badge, outlined, BOLD);
  r.drawText(ROW_FONT, MARGIN_X + bw + 10, centered(r, ROW_FONT, y, h), rec.get(1), true, BOLD);
  dottedRule(r, MARGIN_X, RIGHT_EDGE, y + h - 1);
  return h;
}

int drawFeat(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  const int h = HEIGHT_FEAT;
  if (y + h > bottom) return -1;
  const int indent = rec.get(3)[0] == '1' ? FEAT_CHILD_INDENT : 0;
  const int kindW = 96;
  char kind[24];
  upper(rec.get(0), kind, sizeof(kind));
  r.drawText(CAPS_FONT, MARGIN_X + indent, centered(r, CAPS_FONT, y, h),
             r.truncatedText(CAPS_FONT, kind, kindW - 6, BOLD).c_str(), true, BOLD);
  char level[16];
  snprintf(level, sizeof(level), "%s %s", tr(STR_CHAR_LEVEL_SHORT), rec.get(2));
  const int levelW = r.getTextWidth(CAPS_FONT, level, REGULAR);
  const int nameX = MARGIN_X + indent + kindW;
  r.drawText(TEXT_FONT, nameX, centered(r, TEXT_FONT, y, h),
             r.truncatedText(TEXT_FONT, rec.get(1), RIGHT_EDGE - levelW - 8 - nameX, BOLD).c_str(), true, BOLD);
  drawRight(r, CAPS_FONT, RIGHT_EDGE, centered(r, CAPS_FONT, y, h), level, REGULAR);
  dottedRule(r, MARGIN_X, RIGHT_EDGE, y + h - 1);
  return h;
}

int drawParagraph(const GfxRenderer& r, const Record& rec, int y, int bottom) {
  const int top = y + HEIGHT_PARAGRAPH_TOP;
  const int maxLines = (bottom - top) / HEIGHT_PARAGRAPH_LINE;
  if (maxLines <= 0) return -1;
  const auto lines = r.wrappedText(TEXT_FONT, rec.get(0), CONTENT_WIDTH, maxLines, REGULAR);
  int ly = top;
  for (const auto& line : lines) {
    r.drawText(TEXT_FONT, MARGIN_X, ly + (HEIGHT_PARAGRAPH_LINE - r.getLineHeight(TEXT_FONT)) / 2, line.c_str(), true,
               REGULAR);
    ly += HEIGHT_PARAGRAPH_LINE;
  }
  return ly - y;
}

// Draws one record at y. Returns the height used (0 for records that take no
// space, such as unknown tags) or -1 when it does not fit above bottom.
// `consumed` is the number of records drawn: a tile row takes several.
int drawRecord(const GfxRenderer& r, const Doc& doc, const Page& page, uint16_t i, int y, int bottom, int& consumed) {
  const Record& rec = doc.records[page.first + i];
  consumed = 1;
  switch (rec.tag) {
    case 'H':
      return drawHeading(r, rec, y, bottom);
    case 'S':
    case 'B': {
      const bool filled = rec.tag == 'B';
      const int n = drawTileRow(r, doc, page, i, y, bottom, filled);
      if (n < 0) return -1;
      consumed = n;
      return filled ? HEIGHT_BLACK_TILE_ROW : HEIGHT_STAT_TILE_ROW;
    }
    case 'Q':
      return drawTwoColumn(r, rec, y, bottom);
    case 'A':
      return drawAttributes(r, rec, y, bottom);
    case 'K':
    case 'R':
    case 'D':
      return drawKeyValue(r, rec, y, bottom);
    case 'L':
      return drawSkill(r, rec, y, bottom);
    case 'W':
      return drawStrike(r, rec, y, bottom);
    case 'M':
      return drawSpell(r, rec, y, bottom);
    case 'N':
      return drawAction(r, rec, y, bottom);
    case 'F':
      return drawFeat(r, rec, y, bottom);
    case 'P':
      return drawParagraph(r, rec, y, bottom);
    default:
      // Unknown tags take no space, so newer files stay readable.
      return 0;
  }
}

}  // namespace

void drawPage(const GfxRenderer& r, const Doc& doc, uint8_t pageIndex) {
  if (pageIndex >= doc.pageCount) return;
  const Page& page = doc.pages[pageIndex];
  drawHeader(r, doc, page);
  int y = CONTENT_TOP;
  for (uint16_t i = 0; i < page.count;) {
    int consumed = 1;
    const int used = drawRecord(r, doc, page, i, y, CONTENT_BOTTOM, consumed);
    if (used < 0) {
      LOG_INF("CHAR", "page %u clipped at record %u (%c)", static_cast<unsigned>(pageIndex), static_cast<unsigned>(i),
              doc.records[page.first + i].tag);
      break;
    }
    y += used;
    i += static_cast<uint16_t>(consumed);
  }
  drawFooter(r, doc, pageIndex);
}

}  // namespace sb

#endif  // CHARREADER_ENABLED
