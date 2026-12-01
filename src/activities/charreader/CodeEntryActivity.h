#pragma once

#include <SbIndex.h>

#include <cstdint>
#include <memory>

#include "CharReaderConfig.h"
#include "activities/Activity.h"
#include "components/UiAppHost.h"

// Character Reader's first screen: enter a six-digit Pathbuilder export code,
// join Wi-Fi, download /c/<code>.sb from the configured server, save it, and
// open the viewer. The most recently saved character opens without a network.
// Touch boards get a keypad; button boards get a digit wheel.
class CodeEntryActivity final : public Activity, private UiAppHost {
  enum class State : uint8_t { Entering, Connecting, Fetching, Failed };

  CharReaderConfig config;
  // About 5 KiB of fixed entries; loaded in onEnter.
  std::unique_ptr<sb::Index> index;
  State state = State::Entering;
  char digits[7] = {};
  uint8_t count = 0;
  // Digit wheel: the value shown in the active box.
  uint8_t wheel = 0;
  // Set while a long press of Select is being handled, so its release is ignored.
  bool longPressHandled = false;
  // Set by the Wi-Fi result; the next loop() draws "Fetching" and then fetches.
  bool fetchPending = false;
  const char* message = nullptr;
  freeink::ui::KeyGridKey keys[12];

  static void entryScreen(UiScreen& screen, void* user);
  static void onKey(const freeink::ui::ActionEvent& event, void* user);
  static void onHome(const freeink::ui::ActionEvent& event, void* user);
  static void onSavedRow(const freeink::ui::ActionEvent& event, void* user);
  void buildScreen(UiScreen& screen);
  void loopButtons();
  void pressDigit(uint8_t digit);
  void deleteDigit();
  void startFetch();
  void fetch();
  void fail(const char* text);
  bool save(const char* body, size_t length);
  void openCharacter(const char* code);
  void drawEntry();
  void drawDigitBoxes(int top);

 public:
  explicit CodeEntryActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state == State::Connecting || state == State::Fetching; }
};
