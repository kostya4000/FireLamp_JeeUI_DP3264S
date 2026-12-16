#pragma once
// Adapter compatibility layer for clock styles ported from AnimatedPixelClock
// (https://github.com/Keralots/AnimatedPixelClock, MIT License).
// The original code draws through a global Adafruit-GFX-like `display` object;
// here `pc_display` forwards those calls to the active LedFB_GFX canvas.

#include <stdint.h>
#include "../config/config.h"

class LedFB_GFX;

class PixelClockDisplay {
    LedFB_GFX* _gfx{nullptr};
    int16_t _ox{0}, _oy{0};   // scene offset (Cycle All Styles)
public:
    void setTarget(LedFB_GFX* gfx){ _gfx = gfx; }
    LedFB_GFX* target() const { return _gfx; }
    void setOffset(int16_t x, int16_t y){ _ox = x; _oy = y; }
    int16_t offX() const { return _ox; }
    int16_t offY() const { return _oy; }

    void clearDisplay();
    void drawPixel(int16_t x, int16_t y, uint16_t color);
    void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);
    void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color);
    void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color);
    void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
    void drawCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color);
    void fillCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color);
    void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                      int16_t x2, int16_t y2, uint16_t color);

    void setCursor(int16_t x, int16_t y);
    void setTextColor(uint16_t c);
    void setTextSize(uint8_t s);
    size_t print(const char* s);
    size_t print(char c);

    // Blit a 1-bit monochrome mask (MSB first, row stride (w+7)/8) in color.
    void blitMask(int16_t x, int16_t y, const uint8_t* mask, int16_t w, int16_t h, uint16_t color);

    // Compatibility stubs (not used by the ported renderers on HUB75/canvas).
    uint8_t* getBuffer() { return nullptr; }
};

extern PixelClockDisplay pc_display;

#ifndef DISPLAY_WHITE
#define DISPLAY_WHITE 0xFFFF
#endif
#ifndef DISPLAY_BLACK
#define DISPLAY_BLACK 0x0000
#endif

// Time-digit + colon color for the active clock style (defined in clock_common.cpp).
uint16_t digitColor();

// Returns the configured RGB565 color for a ColorSlot.
#define SPRITE_COLOR(slot) (settings.spriteColors[(slot)])

// Time helpers supplied by the FireLamp integration shim.
bool getTimeWithTimeout(struct tm* timeinfo, unsigned long timeout_ms);
bool peekLocalTime(struct tm* info);
