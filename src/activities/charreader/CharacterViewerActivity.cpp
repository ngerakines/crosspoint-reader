#include "CharacterViewerActivity.h"

#include "CharReaderFeature.h"
#if CHARREADER_ENABLED

#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "CharReaderEntry.h"
#include "CodeEntryActivity.h"
#include "MappedInputManager.h"
#include "SbPageRenderer.h"
#include "fontIds.h"

std::unique_ptr<Activity> makeCharReaderEntry(GfxRenderer& renderer, MappedInputManager& mappedInput) {
  return makeUniqueNoThrow<CodeEntryActivity>(renderer, mappedInput);
}

void CharacterViewerActivity::goToCodeEntry() {
  auto entry = makeCharReaderEntry(renderer, mappedInput);
  if (!entry) {
    LOG_ERR("CHAR", "OOM: code entry; going home");
    activityManager.goHome();
    return;
  }
  activityManager.replaceActivity(std::move(entry));
}

bool CharacterViewerActivity::handleHomeGesture() {
  goToCodeEntry();
  return true;
}

CharacterViewerActivity::Load CharacterViewerActivity::load() {
  if (!Storage.exists(path.c_str())) {
    LOG_INF("CHAR", "no saved character at %s", path.c_str());
    return Load::Missing;
  }
  HalFile file;
  if (!Storage.openFileForRead("CHAR", path.c_str(), file)) {
    LOG_ERR("CHAR", "cannot open %s", path.c_str());
    return Load::Unreadable;
  }
  const size_t size = file.fileSize();
  if (size == 0 || size > sb::MAX_FILE_BYTES) {
    LOG_ERR("CHAR", "%s is %u bytes", path.c_str(), static_cast<unsigned>(size));
    return Load::Unreadable;
  }
  // One buffer for the file (at most 32 KiB) and one Doc (about 31 KiB), held
  // while the viewer is open and freed in onExit().
  buffer = makeUniqueNoThrow<char[]>(size + 1);
  if (!buffer) {
    LOG_ERR("CHAR", "OOM: file buffer (%u bytes)", static_cast<unsigned>(size + 1));
    return Load::Unreadable;
  }
  doc = makeUniqueNoThrow<sb::Doc>();
  if (!doc) {
    LOG_ERR("CHAR", "OOM: document (%u bytes)", static_cast<unsigned>(sizeof(sb::Doc)));
    return Load::Unreadable;
  }
  const int read = file.read(buffer.get(), size);
  file.close();
  if (read != static_cast<int>(size)) {
    LOG_ERR("CHAR", "short read of %s: %d of %u bytes", path.c_str(), read, static_cast<unsigned>(size));
    return Load::Unreadable;
  }
  buffer[size] = '\0';
  sb::Error error = sb::Error::None;
  if (!sb::parse(buffer.get(), size, *doc, &error)) {
    LOG_ERR("CHAR", "%s did not parse: %s", path.c_str(), sb::errorName(error));
    return Load::Unreadable;
  }
  LOG_INF("CHAR", "opened %s: %u pages, %u records", path.c_str(), static_cast<unsigned>(doc->pageCount),
          static_cast<unsigned>(doc->recordCount));
  return Load::Ok;
}

void CharacterViewerActivity::onEnter() {
  Activity::onEnter();
  {
    // A queued render must not see the document half loaded.
    RenderLock lock(*this);
    config.load();
    status = load();
    if (status != Load::Ok) {
      doc.reset();
      buffer.reset();
    }
    page = 0;
    turns = 0;
    fullRefreshPending = true;
  }
  requestUpdate();
}

void CharacterViewerActivity::onExit() {
  Activity::onExit();
  doc.reset();
  buffer.reset();
  status = Load::Missing;
}

void CharacterViewerActivity::turnPage(int step) {
  {
    RenderLock lock(*this);
    const int count = doc->pageCount;
    page = static_cast<uint8_t>((page + count + step) % count);
    ++turns;
    if (turns % config.fullRefreshEvery == 0) fullRefreshPending = true;
  }
  requestUpdate();
}

void CharacterViewerActivity::loop() {
  using Button = MappedInputManager::Button;
  if (mappedInput.wasReleased(Button::Back) || mappedInput.wasBackGesture()) {
    // On the release, so the next screen does not see it.
    goToCodeEntry();
    return;
  }
  if (status != Load::Ok) return;
  // X4 Pro: Right (GPIO7) maps to Down and Left (GPIO0) to Up. X4 Classic: the
  // side keys map to Up and Down and the front Prev and Next keys to Left and
  // Right. PageForward follows a reader setting, so it is not used here.
  if (mappedInput.wasPressed(Button::Down) || mappedInput.wasPressed(Button::Right)) {
    turnPage(+1);
    return;
  }
  if (mappedInput.wasPressed(Button::Up) || mappedInput.wasPressed(Button::Left)) {
    turnPage(-1);
    return;
  }
  int x = 0;
  int y = 0;
  if (mappedInput.hasTouch() && mappedInput.wasScreenTapped(x, y)) {
    // The footer's Home chip returns to code entry; elsewhere the right half
    // turns forward and the left half back.
    if (y >= sb::layout::FOOTER_CHIP_TOP && x < renderer.getScreenWidth() / 3) {
      goToCodeEntry();
    } else {
      turnPage(x >= renderer.getScreenWidth() / 2 ? +1 : -1);
    }
  }
}

void CharacterViewerActivity::render(RenderLock&&) {
  renderer.clearScreen();
  if (status == Load::Ok) {
    sb::drawPage(renderer, *doc, page);
  } else {
    const char* message = status == Load::Missing ? tr(STR_CHAR_NONE_SAVED) : tr(STR_CHAR_BAD_FILE);
    const int top = (renderer.getScreenHeight() - renderer.getLineHeight(UI_12_FONT_ID)) / 2;
    renderer.drawCenteredText(UI_12_FONT_ID, top, message, true, EpdFontFamily::BOLD);
  }
  const auto mode = fullRefreshPending ? HalDisplay::FULL_REFRESH : HalDisplay::FAST_REFRESH;
  fullRefreshPending = false;
  renderer.displayBuffer(mode);
}

#endif  // CHARREADER_ENABLED
