#include "display/display.h"
#include "ledfb.hpp"
#include "gfx_helpers.hpp"
#include <font/glcdfont.h>

// Global display adapter used by the ported AnimatedPixelClock renderers.
// Drawing goes through safe pixel helpers (see gfx_helpers.hpp) because
// LedFB_GFX does not implement Arduino_Canvas bulk rectangle/line operations.
PixelClockDisplay pc_display;

namespace {
int16_t _cx = 0, _cy = 0;
uint8_t _ts = 1;
uint16_t _tc = 0xFFFF;

void drawGlyph(char ch) {
    LedFB_GFX* g = pc_display.target();
    if (!g) return;
    unsigned char c = (unsigned char)ch;
    const int16_t ox = pc_display.offX();
    const int16_t oy = pc_display.offY();
    for (int i = 0; i < 5; ++i) {
        uint8_t line = pgm_read_byte(&font[c * 5 + i]);
        for (int j = 0; j < 8; ++j, line >>= 1) {
            if (line & 1)
                gfxh::fillRect(g, _cx + i * _ts + ox, _cy + j * _ts + oy, _ts, _ts, _tc);
        }
    }
    _cx += 6 * _ts;
}
}

void PixelClockDisplay::clearDisplay() { if (_gfx) _gfx->fillScreen((uint16_t)0); }
void PixelClockDisplay::drawPixel(int16_t x, int16_t y, uint16_t color) { gfxh::px(_gfx, x + _ox, y + _oy, color); }
void PixelClockDisplay::drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color) { gfxh::line(_gfx, x0 + _ox, y0 + _oy, x1 + _ox, y1 + _oy, color); }
void PixelClockDisplay::drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) { gfxh::hline(_gfx, x + _ox, y + _oy, w, color); }
void PixelClockDisplay::drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) { gfxh::vline(_gfx, x + _ox, y + _oy, h, color); }
void PixelClockDisplay::drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) { gfxh::drawRect(_gfx, x + _ox, y + _oy, w, h, color); }
void PixelClockDisplay::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) { gfxh::fillRect(_gfx, x + _ox, y + _oy, w, h, color); }
void PixelClockDisplay::drawCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color) { gfxh::circle(_gfx, x0 + _ox, y0 + _oy, r, color); }
void PixelClockDisplay::fillCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color) { gfxh::fillCircle(_gfx, x0 + _ox, y0 + _oy, r, color); }
void PixelClockDisplay::fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                                     int16_t x2, int16_t y2, uint16_t color) { gfxh::fillTriangle(_gfx, x0 + _ox, y0 + _oy, x1 + _ox, y1 + _oy, x2 + _ox, y2 + _oy, color); }

void PixelClockDisplay::setCursor(int16_t x, int16_t y) { _cx = x; _cy = y; }
void PixelClockDisplay::setTextColor(uint16_t c) { _tc = c; }
void PixelClockDisplay::setTextSize(uint8_t s) { _ts = s ? s : 1; }
size_t PixelClockDisplay::print(const char* s) {
    if (!s) return 0;
    size_t n = 0;
    for (; *s; ++s, ++n) {
        if (*s == '\n') { _cx = 0; _cy += _ts * 8; }
        else if (*s != '\r') drawGlyph(*s);
    }
    return n;
}
size_t PixelClockDisplay::print(char c) {
    char buf[2] = {c, 0};
    return print(buf);
}

void PixelClockDisplay::blitMask(int16_t x, int16_t y, const uint8_t* mask, int16_t w, int16_t h, uint16_t color) {
    if (!_gfx || !mask) return;
    const int bw = (w + 7) / 8;
    for (int j = 0; j < h; ++j) {
        const uint8_t* row = mask + j * bw;
        for (int i = 0; i < w; ++i) {
            if (row[i >> 3] & (0x80 >> (i & 7)))
                gfxh::px(_gfx, x + i, y + j, color);
        }
    }
}
