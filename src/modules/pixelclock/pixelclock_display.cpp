#include "display/display.h"
#include "ledfb.hpp"

// Global display adapter used by the ported AnimatedPixelClock renderers.
PixelClockDisplay pc_display;

void PixelClockDisplay::clearDisplay(){ if (_gfx) _gfx->fillScreen((uint16_t)0); }
void PixelClockDisplay::drawPixel(int16_t x, int16_t y, uint16_t color){ if (_gfx) _gfx->drawPixel(x, y, color); }
void PixelClockDisplay::drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color){ if (_gfx) _gfx->drawLine(x0, y0, x1, y1, color); }
void PixelClockDisplay::drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color){ if (_gfx) _gfx->drawFastHLine(x, y, w, color); }
void PixelClockDisplay::drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color){ if (_gfx) _gfx->drawFastVLine(x, y, h, color); }
void PixelClockDisplay::drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color){ if (_gfx) _gfx->drawRect(x, y, w, h, color); }
void PixelClockDisplay::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color){ if (_gfx) _gfx->fillRect(x, y, w, h, color); }
void PixelClockDisplay::drawCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color){ if (_gfx) _gfx->drawCircle(x0, y0, r, color); }
void PixelClockDisplay::fillCircle(int16_t x0, int16_t y0, int16_t r, uint16_t color){ if (_gfx) _gfx->fillCircle(x0, y0, r, color); }
void PixelClockDisplay::fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                                     int16_t x2, int16_t y2, uint16_t color){ if (_gfx) _gfx->fillTriangle(x0, y0, x1, y1, x2, y2, color); }
void PixelClockDisplay::setCursor(int16_t x, int16_t y){ if (_gfx) _gfx->setCursor(x, y); }
void PixelClockDisplay::setTextColor(uint16_t c){ if (_gfx) _gfx->setTextColor(c); }
void PixelClockDisplay::setTextSize(uint8_t s){ if (_gfx) _gfx->setTextSize(s); }
size_t PixelClockDisplay::print(const char* s){ return _gfx ? _gfx->print(s) : 0; }
size_t PixelClockDisplay::print(char c){ return _gfx ? _gfx->print(c) : 0; }
