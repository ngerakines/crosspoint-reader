#include "CodeEntryActivity.h"

#include "CharReaderFeature.h"
#if CHARREADER_ENABLED

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <SbDoc.h>
#include <WiFi.h>
#include <mbedtls/sha256.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "CharacterViewerActivity.h"
#include "MappedInputManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"

namespace fui = freeink::ui;

namespace {

constexpr fui::ActionId ACTION_KEY = 1;
constexpr fui::ActionId ACTION_SAVED_ROW = 2;
constexpr fui::ActionId ACTION_HOME = 3;
constexpr int16_t KEY_DELETE = -1;
constexpr int16_t KEY_GET = -2;

// Layout of the approved "Home: enter code" artboard on the 480x800 canvas.
constexpr int MARGIN_X = 28;
constexpr int WIDTH = 480 - 2 * MARGIN_X;
constexpr int BRAND_TOP = 24;
constexpr int BRAND_RULE_Y = 58;
// The Home chip sits at the right end of the brand row.
constexpr int HOME_CHIP_WIDTH = 96;
constexpr int HOME_CHIP_HEIGHT = 40;
constexpr int HOME_CHIP_TOP = 12;
constexpr int TITLE_TOP = 78;
constexpr int BOXES_TOP = 134;
constexpr int BOX_WIDTH = 64;
constexpr int BOX_HEIGHT = 72;
constexpr int BOX_GAP = 8;
constexpr int HELP_TOP = 226;
constexpr int KEYPAD_TOP = 290;
constexpr int KEY_HEIGHT = 74;
constexpr int KEY_GAP = 10;
constexpr int SAVED_TOP = 720;
constexpr int SAVED_HEIGHT = 56;

constexpr int BRAND_FONT = CHAR_20_FONT_ID;
constexpr int TITLE_FONT = CHAR_30_FONT_ID;
// Digits and signs only.
constexpr int DIGIT_FONT = CHAR_46_FONT_ID;
constexpr int TEXT_FONT = CHAR_18_FONT_ID;
constexpr int CHIP_FONT = CHAR_20_FONT_ID;

const char* messageForStatus(int status) {
  switch (status) {
    case 400:
      return tr(STR_CHAR_ERR_CODE);
    case 404:
      return tr(STR_CHAR_ERR_NOT_IMPORTED);
    case 429:
      return tr(STR_CHAR_ERR_RATE);
    case 0:
      return tr(STR_CHAR_ERR_UNREACHABLE);
    default:
      return tr(STR_CHAR_ERR_OTHER);
  }
}

void radioOff() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

// "sb1-" and the first 12 hex digits of the SHA-256, quoted: the server's ETag.
bool etagFor(const char* body, size_t length, char* out, size_t size) {
  unsigned char digest[32];
  if (mbedtls_sha256(reinterpret_cast<const unsigned char*>(body), length, digest, 0) != 0) return false;
  snprintf(out, size, "\"sb1-%02x%02x%02x%02x%02x%02x\"", digest[0], digest[1], digest[2], digest[3], digest[4],
           digest[5]);
  return true;
}

// Writes data to path through path + ".part" and a rename.
bool writeAtomically(const char* path, const char* data, size_t length) {
  char part[96];
  snprintf(part, sizeof(part), "%s.part", path);
  HalFile f = Storage.open(part, O_WRONLY | O_CREAT | O_TRUNC);
  if (!f) {
    LOG_ERR("CHAR", "cannot open %s", part);
    return false;
  }
  const size_t written = f.write(data, length);
  f.close();
  if (written != length) {
    LOG_ERR("CHAR", "short write to %s: %u of %u", part, static_cast<unsigned>(written), static_cast<unsigned>(length));
    Storage.remove(part);
    return false;
  }
  if (!Storage.replaceFile(part, path)) {
    LOG_ERR("CHAR", "cannot replace %s", path);
    Storage.remove(part);
    return false;
  }
  return true;
}

void codePath(char* out, size_t size, const char* code, const char* suffix) {
  snprintf(out, size, "%s/%s%s", CharReaderConfig::DIR, code, suffix);
}

}  // namespace

CodeEntryActivity::CodeEntryActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("CharCodeEntry", renderer, mappedInput), UiAppHost(renderer) {}

void CodeEntryActivity::onEnter() {
  Activity::onEnter();
  config.load();
  index = makeUniqueNoThrow<sb::Index>();
  if (!index) {
    LOG_ERR("CHAR", "OOM: index (%u bytes)", static_cast<unsigned>(sizeof(sb::Index)));
  } else {
    std::string text;
    if (Storage.exists(CharReaderConfig::INDEX_PATH) &&
        Storage.readFileToString("CHAR", CharReaderConfig::INDEX_PATH, CharReaderConfig::INDEX_READ_CAP, text)) {
      sb::parseIndex(text.data(), text.size(), *index);
    }
  }
  static const char* const DIGIT_LABELS[10] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
  for (int i = 0; i < 9; ++i) {
    keys[i] = fui::KeyGridKey{};
    keys[i].label = DIGIT_LABELS[i + 1];
    keys[i].value = static_cast<int16_t>(i + 1);
  }
  keys[9] = fui::KeyGridKey{};
  keys[9].label = tr(STR_CHAR_DELETE);
  keys[9].kind = fui::KeyKind::Delete;
  keys[9].value = KEY_DELETE;
  keys[10] = fui::KeyGridKey{};
  keys[10].label = DIGIT_LABELS[0];
  keys[10].value = 0;
  keys[11] = fui::KeyGridKey{};
  keys[11].label = tr(STR_CHAR_GET);
  keys[11].kind = fui::KeyKind::Ok;
  keys[11].value = KEY_GET;

  resetUi();
  app.on(ACTION_KEY, &CodeEntryActivity::onKey, this);
  app.on(ACTION_SAVED_ROW, &CodeEntryActivity::onSavedRow, this);
  app.on(ACTION_HOME, &CodeEntryActivity::onHome, this);
  app.setScreen(&CodeEntryActivity::entryScreen, this);
  requestUpdate();
}

void CodeEntryActivity::onExit() {
  Activity::onExit();
  index.reset();
}

void CodeEntryActivity::entryScreen(UiScreen& screen, void* user) {
  static_cast<CodeEntryActivity*>(user)->buildScreen(screen);
}

void CodeEntryActivity::buildScreen(UiScreen& screen) {
  if (!mappedInput.hasTouch()) return;
  fui::KeyGridProps grid;
  grid.keys = keys;
  grid.rows = 4;
  grid.cols = 3;
  grid.action = ACTION_KEY;
  grid.inputMask = fui::InputTouch;
  grid.gap = KEY_GAP;
  const int16_t gridHeight = static_cast<int16_t>(4 * KEY_HEIGHT + 3 * KEY_GAP);
  fui::keyGrid(screen.frame(), fui::Rect{MARGIN_X, KEYPAD_TOP, WIDTH, gridHeight}, grid);

  fui::ButtonProps home;
  home.label = tr(STR_CHAR_HOME);
  home.action = ACTION_HOME;
  home.inputMask = fui::InputTouch;
  fui::button(screen.frame(),
              fui::Rect{static_cast<int16_t>(MARGIN_X + WIDTH - HOME_CHIP_WIDTH), HOME_CHIP_TOP, HOME_CHIP_WIDTH,
                        HOME_CHIP_HEIGHT},
              home);

  if (index && index->count > 0) {
    static char label[128];
    snprintf(label, sizeof(label), "%s  \xC2\xB7  %s", index->entries[0].name, index->entries[0].classLevel);
    fui::ButtonProps row;
    row.label = label;
    row.action = ACTION_SAVED_ROW;
    row.inputMask = fui::InputTouch;
    fui::button(screen.frame(), fui::Rect{MARGIN_X, SAVED_TOP, WIDTH, SAVED_HEIGHT}, row);
  }
}

void CodeEntryActivity::onKey(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<CodeEntryActivity*>(user);
  if (self->state == State::Connecting || self->state == State::Fetching) return;
  if (self->state == State::Failed) self->state = State::Entering;
  if (event.value >= 0 && event.value <= 9) {
    self->pressDigit(static_cast<uint8_t>(event.value));
  } else if (event.value == KEY_DELETE) {
    self->deleteDigit();
  } else if (event.value == KEY_GET && self->count == 6) {
    self->app.clearTapFlash();
    self->startFetch();
  }
  self->requestUpdate();
}

void CodeEntryActivity::onHome(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<CodeEntryActivity*>(user);
  if (self->state == State::Connecting || self->state == State::Fetching) return;
  self->app.clearTapFlash();
  activityManager.goHome();
}

void CodeEntryActivity::onSavedRow(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<CodeEntryActivity*>(user);
  if (self->state == State::Connecting || self->state == State::Fetching) return;
  if (self->index && self->index->count > 0) {
    self->app.clearTapFlash();
    self->openCharacter(self->index->entries[0].code);
  }
}

void CodeEntryActivity::pressDigit(uint8_t digit) {
  if (count >= 6) return;
  digits[count++] = static_cast<char>('0' + digit);
  digits[count] = '\0';
}

void CodeEntryActivity::deleteDigit() {
  if (count == 0) return;
  digits[--count] = '\0';
}

void CodeEntryActivity::loop() {
  if (fetchPending) {
    fetchPending = false;
    state = State::Fetching;
    // Show "Fetching" before the blocking download.
    requestUpdateAndWait();
    fetch();
    return;
  }
  if (mappedInput.wasBackGesture() && state != State::Connecting && state != State::Fetching) {
    // Left-edge swipe: CrossPoint's back gesture, for boards without a usable Home key.
    activityManager.goHome();
    return;
  }
  if (mappedInput.hasTouch()) {
    const auto route = routeTouch(mappedInput);
    if (route.routed && app.invalidated()) requestUpdate();
    return;
  }
  loopButtons();
}

// Digit wheel for button boards (X4 Classic): Prev and Next change the digit,
// Select takes it and fetches after the sixth, Back deletes, and holding
// Select reopens the saved character.
void CodeEntryActivity::loopButtons() {
  using Button = MappedInputManager::Button;
  if (state == State::Connecting || state == State::Fetching) return;
  if (mappedInput.wasLongPressed(Button::Confirm, 1000) && !longPressHandled) {
    longPressHandled = true;
    if (index && index->count > 0) openCharacter(index->entries[0].code);
    return;
  }
  if (mappedInput.wasReleased(Button::Confirm)) {
    if (longPressHandled) {
      longPressHandled = false;
      return;
    }
    if (state == State::Failed) state = State::Entering;
    if (count < 6) pressDigit(wheel);
    wheel = 0;
    if (count == 6) {
      startFetch();
    }
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(Button::Back)) {
    if (count == 0 && state != State::Failed) {
      // Back from an empty code leaves Character Reader.
      activityManager.goHome();
      return;
    }
    state = State::Entering;
    deleteDigit();
    requestUpdate();
    return;
  }
  if (mappedInput.wasPressed(Button::Right) || mappedInput.wasPressed(Button::Down)) {
    wheel = static_cast<uint8_t>((wheel + 1) % 10);
    if (state == State::Failed) state = State::Entering;
    requestUpdate();
  } else if (mappedInput.wasPressed(Button::Left) || mappedInput.wasPressed(Button::Up)) {
    wheel = static_cast<uint8_t>((wheel + 9) % 10);
    if (state == State::Failed) state = State::Entering;
    requestUpdate();
  }
}

void CodeEntryActivity::startFetch() {
  if (config.server[0] == '\0') {
    fail(tr(STR_CHAR_NO_SERVER));
    return;
  }
  state = State::Connecting;
  requestUpdate();
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("CHAR", "OOM: Wi-Fi screen");
    fail(tr(STR_CHAR_LOW_MEMORY));
    return;
  }
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    const bool connected = !result.isCancelled && std::holds_alternative<WifiResult>(result.data) &&
                           std::get<WifiResult>(result.data).connected;
    if (!connected) {
      radioOff();
      fail(tr(STR_CHAR_NO_WIFI));
      return;
    }
    fetchPending = true;
  });
}

void CodeEntryActivity::fetch() {
  if (ESP.getFreeHeap() < HttpDownloader::MIN_TLS_FREE_HEAP ||
      ESP.getMaxAllocHeap() < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    radioOff();
    fail(tr(STR_CHAR_LOW_MEMORY));
    return;
  }
  // The download is held in one buffer of at most 32 KiB until it is validated.
  auto body = makeUniqueNoThrow<char[]>(sb::MAX_FILE_BYTES + 1);
  if (!body) {
    LOG_ERR("CHAR", "OOM: download buffer (%u bytes)", static_cast<unsigned>(sb::MAX_FILE_BYTES + 1));
    radioOff();
    fail(tr(STR_CHAR_LOW_MEMORY));
    return;
  }
  std::string url = config.server;
  while (!url.empty() && url.back() == '/') url.pop_back();
  url += "/c/";
  url += digits;
  url += ".sb";

  char path[64];
  codePath(path, sizeof(path), digits, ".sb");
  const sb::IndexEntry* saved = index ? sb::findEntry(*index, digits) : nullptr;
  const bool haveCopy = saved && Storage.exists(path);

  HttpDownloader::FetchOptions options;
  int status = 0;
  options.statusOut = &status;
  if (haveCopy && saved->etag[0]) options.headers.emplace_back("If-None-Match", saved->etag);

  size_t length = 0;
  char* buffer = body.get();
  const bool ok = HttpDownloader::fetchUrl(
      url,
      [buffer, &length](const uint8_t* data, size_t len) {
        if (length + len > sb::MAX_FILE_BYTES) return false;
        memcpy(buffer + length, data, len);
        length += len;
        return true;
      },
      options);
  radioOff();
  LOG_INF("CHAR", "fetch ok=%d status=%d bytes=%u", ok, status, static_cast<unsigned>(length));

  if (status == 304 && haveCopy) {
    openCharacter(digits);
    return;
  }
  if (!ok) {
    fail(messageForStatus(status));
    return;
  }
  sb::Error error = sb::Error::None;
  if (!sb::validate(buffer, length, &error)) {
    LOG_ERR("CHAR", "download did not validate: %s", sb::errorName(error));
    fail(tr(STR_CHAR_BAD_FILE));
    return;
  }
  if (!save(buffer, length)) {
    fail(tr(STR_CHAR_ERR_OTHER));
    return;
  }
  body.reset();
  openCharacter(digits);
}

bool CodeEntryActivity::save(const char* body, size_t length) {
  if (!Storage.ensureDirectoryExists(CharReaderConfig::DIR)) {
    LOG_ERR("CHAR", "cannot create %s", CharReaderConfig::DIR);
    return false;
  }
  char path[64];
  codePath(path, sizeof(path), digits, ".sb");
  if (!writeAtomically(path, body, length)) return false;
  if (!index) return true;

  sb::IndexEntry entry;
  sb::copyField(entry.code, sizeof(entry.code), digits);
  sb::readTitle(body, length, entry.name, sizeof(entry.name), entry.classLevel, sizeof(entry.classLevel));
  if (!etagFor(body, length, entry.etag, sizeof(entry.etag))) entry.etag[0] = '\0';
  entry.savedAt = static_cast<uint32_t>(time(nullptr));
  sb::upsertEntry(*index, entry);

  // The index is a few KiB at most; write it from a temporary buffer.
  auto text = makeUniqueNoThrow<char[]>(CharReaderConfig::INDEX_READ_CAP);
  if (!text) {
    LOG_ERR("CHAR", "OOM: index text (%u bytes)", static_cast<unsigned>(CharReaderConfig::INDEX_READ_CAP));
    return true;  // The character is saved; only the index is stale.
  }
  const size_t n = sb::writeIndex(*index, text.get(), CharReaderConfig::INDEX_READ_CAP);
  if (n == 0 || !writeAtomically(CharReaderConfig::INDEX_PATH, text.get(), n)) {
    LOG_ERR("CHAR", "index rewrite failed");
  }
  return true;
}

void CodeEntryActivity::fail(const char* text) {
  message = text;
  state = State::Failed;
  requestUpdate();
}

void CodeEntryActivity::openCharacter(const char* code) {
  char path[64];
  codePath(path, sizeof(path), code, ".sb");
  auto viewer = makeUniqueNoThrow<CharacterViewerActivity>(renderer, mappedInput, std::string(path));
  if (!viewer) {
    LOG_ERR("CHAR", "OOM: viewer");
    fail(tr(STR_CHAR_LOW_MEMORY));
    return;
  }
  activityManager.replaceActivity(std::move(viewer));
}

void CodeEntryActivity::drawDigitBoxes(int top) {
  const bool wheelMode = !mappedInput.hasTouch();
  for (int i = 0; i < 6; ++i) {
    const int x = MARGIN_X + i * (BOX_WIDTH + BOX_GAP);
    const bool active = i == count && state == State::Entering;
    char text[2] = {i < count ? digits[i] : '\0', '\0'};
    if (wheelMode && active) {
      text[0] = static_cast<char>('0' + wheel);
      renderer.fillRect(x, top, BOX_WIDTH, BOX_HEIGHT, true);
      // Chevrons above and below the active box show that Prev and Next change it.
      const int cx = x + BOX_WIDTH / 2;
      for (int t = 0; t < 4; ++t) {
        renderer.drawLine(cx - 10, top - 8 - t, cx, top - 16 - t, true);
        renderer.drawLine(cx, top - 16 - t, cx + 10, top - 8 - t, true);
        renderer.drawLine(cx - 10, top + BOX_HEIGHT + 8 + t, cx, top + BOX_HEIGHT + 16 + t, true);
        renderer.drawLine(cx, top + BOX_HEIGHT + 16 + t, cx + 10, top + BOX_HEIGHT + 8 + t, true);
      }
    } else {
      renderer.drawRect(x, top, BOX_WIDTH, BOX_HEIGHT, 3, true);
      if (active) renderer.fillRect(x + 16, top + BOX_HEIGHT - 17, BOX_WIDTH - 32, 5, true);
    }
    if (text[0]) {
      const int w = renderer.getTextWidth(DIGIT_FONT, text, EpdFontFamily::BOLD);
      const int y = top + (BOX_HEIGHT - renderer.getLineHeight(DIGIT_FONT)) / 2;
      renderer.drawText(DIGIT_FONT, x + (BOX_WIDTH - w) / 2, y, text, !(wheelMode && active), EpdFontFamily::BOLD);
    }
  }
}

void CodeEntryActivity::drawEntry() {
  const bool touch = mappedInput.hasTouch();
  char brand[48];
  snprintf(brand, sizeof(brand), "%s", tr(STR_CHAR_BRAND));
  for (char* p = brand; *p; ++p) *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
  renderer.drawText(BRAND_FONT, MARGIN_X, BRAND_TOP, brand, true, EpdFontFamily::BOLD);
  renderer.fillRect(MARGIN_X, BRAND_RULE_Y, WIDTH, 4, true);
  renderer.drawText(TITLE_FONT, MARGIN_X, TITLE_TOP, tr(STR_CHAR_ENTER_CODE), true, EpdFontFamily::BOLD);

  const int boxesTop = touch ? BOXES_TOP : BOXES_TOP + 34;
  drawDigitBoxes(boxesTop);

  // Help text, or the state of the fetch in its place.
  const char* text = tr(STR_CHAR_HELP);
  auto style = EpdFontFamily::REGULAR;
  if (state == State::Connecting) {
    text = tr(STR_CHAR_CONNECTING);
    style = EpdFontFamily::BOLD;
  } else if (state == State::Fetching) {
    text = tr(STR_CHAR_FETCHING);
    style = EpdFontFamily::BOLD;
  } else if (state == State::Failed && message) {
    text = message;
    style = EpdFontFamily::BOLD;
  }
  int y = touch ? HELP_TOP : boxesTop + BOX_HEIGHT + 56;
  for (const auto& line : renderer.wrappedText(TEXT_FONT, text, WIDTH, 3, style)) {
    renderer.drawText(TEXT_FONT, MARGIN_X, y, line.c_str(), true, style);
    y += 26;
  }
  if (touch) {
    // Home chip over the button's touch area, drawn like the viewer's footer chip.
    char home[24];
    snprintf(home, sizeof(home), "%s", tr(STR_CHAR_HOME));
    for (char* p = home; *p; ++p) *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
    const int chipX = MARGIN_X + WIDTH - HOME_CHIP_WIDTH;
    renderer.fillRect(chipX, HOME_CHIP_TOP, HOME_CHIP_WIDTH, HOME_CHIP_HEIGHT, false);
    renderer.drawRect(chipX, HOME_CHIP_TOP, HOME_CHIP_WIDTH, HOME_CHIP_HEIGHT, 2, true);
    const int hw = renderer.getTextWidth(CHIP_FONT, home, EpdFontFamily::BOLD);
    renderer.drawText(CHIP_FONT, chipX + (HOME_CHIP_WIDTH - hw) / 2,
                      HOME_CHIP_TOP + (HOME_CHIP_HEIGHT - renderer.getLineHeight(CHIP_FONT)) / 2, home, true,
                      EpdFontFamily::BOLD);
    const int cellW = (WIDTH - 2 * KEY_GAP) / 3;
    // Digit labels in the artboard's large Plex numerals: FreeInkUI draws key
    // labels in its shared body font, so redraw them inside each key's border.
    for (int i = 0; i < 11; ++i) {
      if (i == 9) continue;  // Delete keeps FreeInkUI's icon.
      const int kx = MARGIN_X + (i % 3) * (cellW + KEY_GAP);
      const int ky = KEYPAD_TOP + (i / 3) * (KEY_HEIGHT + KEY_GAP);
      renderer.fillRect(kx + 3, ky + 3, cellW - 6, KEY_HEIGHT - 6, false);
      const char* label = keys[i].label;
      const int lw = renderer.getTextWidth(DIGIT_FONT, label, EpdFontFamily::BOLD);
      renderer.drawText(DIGIT_FONT, kx + (cellW - lw) / 2, ky + (KEY_HEIGHT - renderer.getLineHeight(DIGIT_FONT)) / 2,
                        label, true, EpdFontFamily::BOLD);
    }
    // The Get key is filled, as in the approved artboard; FreeInkUI styles only Delete.
    const int getX = MARGIN_X + 2 * (cellW + KEY_GAP);
    const int getY = KEYPAD_TOP + 3 * (KEY_HEIGHT + KEY_GAP);
    renderer.fillRect(getX, getY, cellW, KEY_HEIGHT, true);
    char get[16];
    snprintf(get, sizeof(get), "%s", tr(STR_CHAR_GET));
    for (char* p = get; *p; ++p) *p = static_cast<char>(toupper(static_cast<unsigned char>(*p)));
    const int gw = renderer.getTextWidth(CHIP_FONT, get, EpdFontFamily::BOLD);
    renderer.drawText(CHIP_FONT, getX + (cellW - gw) / 2, getY + (KEY_HEIGHT - renderer.getLineHeight(CHIP_FONT)) / 2,
                      get, false, EpdFontFamily::BOLD);
    if (index && index->count > 0) {
      // Saved row over the button's touch area: name left, class and level right.
      renderer.fillRect(MARGIN_X, SAVED_TOP, WIDTH, SAVED_HEIGHT, false);
      renderer.fillRect(MARGIN_X, SAVED_TOP, WIDTH, 2, true);
      renderer.fillRect(MARGIN_X, SAVED_TOP + SAVED_HEIGHT - 2, WIDTH, 2, true);
      const int textY = SAVED_TOP + (SAVED_HEIGHT - renderer.getLineHeight(TEXT_FONT)) / 2;
      const char* level = index->entries[0].classLevel;
      const int lw = renderer.getTextWidth(TEXT_FONT, level);
      renderer.drawText(
          TEXT_FONT, MARGIN_X, textY,
          renderer.truncatedText(TEXT_FONT, index->entries[0].name, WIDTH - lw - 16, EpdFontFamily::BOLD).c_str(), true,
          EpdFontFamily::BOLD);
      renderer.drawText(TEXT_FONT, MARGIN_X + WIDTH - lw, textY, level, true);
    }
  } else {
    y += 8;
    for (const auto& line : renderer.wrappedText(TEXT_FONT, tr(STR_CHAR_HELP_BUTTONS), WIDTH, 3)) {
      renderer.drawText(TEXT_FONT, MARGIN_X, y, line.c_str(), true);
      y += 26;
    }
    if (index && index->count > 0) {
      const int rowTop = y + 18;
      renderer.fillRect(MARGIN_X, rowTop, WIDTH, 2, true);
      renderer.fillRect(MARGIN_X, rowTop + SAVED_HEIGHT - 2, WIDTH, 2, true);
      const int textY = rowTop + (SAVED_HEIGHT - renderer.getLineHeight(TEXT_FONT)) / 2;
      renderer.drawText(TEXT_FONT, MARGIN_X, textY, index->entries[0].name, true, EpdFontFamily::BOLD);
      const char* hold = tr(STR_CHAR_HOLD_SELECT);
      renderer.drawText(TEXT_FONT, MARGIN_X + WIDTH - renderer.getTextWidth(TEXT_FONT, hold), textY, hold, true);
    }
  }
}

void CodeEntryActivity::render(RenderLock&&) {
  renderer.clearScreen();
  // The keypad and saved-character row register their touch areas here.
  if (mappedInput.hasTouch()) renderUi();
  drawEntry();
  if (!mappedInput.hasTouch()) {
    // The approved X4 Classic artboard labels the four front buttons.
    const char* select = count >= 5 ? tr(STR_CHAR_GET) : tr(STR_CHAR_NEXT_DIGIT);
    const auto labels =
        mappedInput.mapLabels(tr(STR_CHAR_DELETE), select, tr(STR_CHAR_DIGIT_DOWN), tr(STR_CHAR_DIGIT_UP));
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

#endif  // CHARREADER_ENABLED
