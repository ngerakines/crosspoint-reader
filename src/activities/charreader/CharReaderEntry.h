#pragma once

#include <memory>

class Activity;
class GfxRenderer;
class MappedInputManager;

// The first Character Reader screen, opened from the home menu; nullptr on OOM.
std::unique_ptr<Activity> makeCharReaderEntry(GfxRenderer& renderer, MappedInputManager& mappedInput);
