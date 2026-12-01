#pragma once

#include <SbDoc.h>

#include <cstdint>

class GfxRenderer;

namespace sb {

// Draws one page of a parsed character into the frame buffer: the header,
// the page's records from top to bottom, and the footer. Does not refresh
// the panel. Records that would pass the content area are clipped and logged.
void drawPage(const GfxRenderer& renderer, const Doc& doc, uint8_t pageIndex);

}  // namespace sb
