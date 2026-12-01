#pragma once

#include <SbDoc.h>

#include <cstdint>
#include <memory>
#include <string>

#include "CharReaderConfig.h"
#include "activities/Activity.h"

// Shows one saved character from the SD card as fixed pages. Next and
// previous wrap at both ends; it never touches the network.
class CharacterViewerActivity final : public Activity {
  enum class Load : uint8_t { Ok, Missing, Unreadable };

  std::string path;
  CharReaderConfig config;
  // The file text; doc's strings point into it.
  std::unique_ptr<char[]> buffer;
  // About 31 KiB, so it lives on the heap rather than in the activity.
  std::unique_ptr<sb::Doc> doc;
  Load status = Load::Missing;
  // Written by loop() under the render lock, read by render().
  uint8_t page = 0;
  uint16_t turns = 0;
  bool fullRefreshPending = true;

  Load load();
  // Moves by step pages, wrapping at both ends.
  void turnPage(int step);
  void goToCodeEntry();

 public:
  explicit CharacterViewerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string path)
      : Activity("CharViewer", renderer, mappedInput), path(std::move(path)) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  // X4 Pro Home key: back to code entry rather than the CrossPoint home screen.
  bool handleHomeGesture() override;
};
