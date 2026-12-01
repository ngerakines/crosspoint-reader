#pragma once

// Character Reader is built only for the X4 Pro and X4 Classic, so other
// targets carry none of its code.
#if (defined(FREEINK_DEVICE_X4PRO) && FREEINK_DEVICE_X4PRO) || \
    (defined(FREEINK_DEVICE_X4CLASSIC) && FREEINK_DEVICE_X4CLASSIC)
#define CHARREADER_ENABLED 1
#else
#define CHARREADER_ENABLED 0
#endif
