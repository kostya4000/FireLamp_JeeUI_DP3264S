#pragma once
// Небольшие безопасные примитивы рисования поверх LedFB_GFX.
// LedFB_GFX переопределяет только writePixelPreclipped/fillScreen, а
// унаследованные от Arduino_Canvas writeFillRectPreclipped/writeFastHLine/
// writeFastVLine пишут в неиспользуемый _framebuffer и фактически ничего не
// делают. Поэтому рисуем через writePixelPreclipped с проверкой границ.

#include <stdint.h>
#include <cmath>
#include "ledfb.hpp"

namespace gfxh {

inline int gw(LedFB_GFX* g) { return g ? g->width() : 0; }
inline int gh(LedFB_GFX* g) { return g ? g->height() : 0; }

inline void px(LedFB_GFX* g, int x, int y, uint16_t color) {
    if (!g) return;
    if (x < 0 || y < 0 || x >= g->width() || y >= g->height()) return;
    g->writePixelPreclipped((int16_t)x, (int16_t)y, color);
}

inline void hline(LedFB_GFX* g, int x, int y, int w, uint16_t color) {
    if (!g || w <= 0) return;
    const int W = g->width(), H = g->height();
    if (y < 0 || y >= H) return;
    int x2 = x + w - 1;
    if (x < 0) x = 0;
    if (x2 >= W) x2 = W - 1;
    for (int i = x; i <= x2; ++i)
        g->writePixelPreclipped((int16_t)i, (int16_t)y, color);
}

inline void vline(LedFB_GFX* g, int x, int y, int h, uint16_t color) {
    if (!g || h <= 0) return;
    const int W = g->width(), H = g->height();
    if (x < 0 || x >= W) return;
    int y2 = y + h - 1;
    if (y < 0) y = 0;
    if (y2 >= H) y2 = H - 1;
    for (int j = y; j <= y2; ++j)
        g->writePixelPreclipped((int16_t)x, (int16_t)j, color);
}

inline void fillRect(LedFB_GFX* g, int x, int y, int w, int h, uint16_t color) {
    if (!g || w <= 0 || h <= 0) return;
    const int W = g->width(), H = g->height();
    int x2 = x + w;
    int y2 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x2 > W) x2 = W;
    if (y2 > H) y2 = H;
    for (int j = y; j < y2; ++j)
        for (int i = x; i < x2; ++i)
            g->writePixelPreclipped((int16_t)i, (int16_t)j, color);
}

inline void drawRect(LedFB_GFX* g, int x, int y, int w, int h, uint16_t color) {
    if (!g || w <= 0 || h <= 0) return;
    hline(g, x, y, w, color);
    hline(g, x, y + h - 1, w, color);
    vline(g, x, y, h, color);
    vline(g, x + w - 1, y, h, color);
}

inline void line(LedFB_GFX* g, int x0, int y0, int x1, int y1, uint16_t color) {
    if (!g) return;
    const bool steep = (y1 > y0 ? y1 - y0 : y0 - y1) > (x1 > x0 ? x1 - x0 : x0 - x1);
    if (steep) { int t = x0; x0 = y0; y0 = t; t = x1; x1 = y1; y1 = t; }
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    int dx = x1 - x0;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int err = dx >> 1;
    int step = (y0 < y1) ? 1 : -1;
    for (; x0 <= x1; ++x0) {
        if (steep) px(g, y0, x0, color);
        else px(g, x0, y0, color);
        err -= dy;
        if (err < 0) { y0 += step; err += dx; }
    }
}

inline void circle(LedFB_GFX* g, int x0, int y0, int r, uint16_t color) {
    if (!g || r < 0) return;
    int f = 1 - r;
    int ddx = 1, ddy = -2 * r;
    int x = 0, y = r;
    px(g, x0, y0 + r, color); px(g, x0, y0 - r, color);
    px(g, x0 + r, y0, color); px(g, x0 - r, y0, color);
    while (x < y) {
        if (f >= 0) { --y; ddy += 2; f += ddy; }
        ++x; ddx += 2; f += ddx;
        px(g, x0 + x, y0 + y, color); px(g, x0 - x, y0 + y, color);
        px(g, x0 + x, y0 - y, color); px(g, x0 - x, y0 - y, color);
        px(g, x0 + y, y0 + x, color); px(g, x0 - y, y0 + x, color);
        px(g, x0 + y, y0 - x, color); px(g, x0 - y, y0 - x, color);
    }
}

inline void fillCircle(LedFB_GFX* g, int x0, int y0, int r, uint16_t color) {
    if (!g || r < 0) return;
    for (int dy = -r; dy <= r; ++dy) {
        int dx = (int)std::sqrt((double)(r * r - dy * dy));
        hline(g, x0 - dx, y0 + dy, 2 * dx + 1, color);
    }
}

inline void fillTriangle(LedFB_GFX* g, int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) {
    if (!g) return;
    // Сортируем по y: v0 сверху, v2 снизу.
    if (y0 > y1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    if (y1 > y2) { int t = x1; x1 = x2; x2 = t; t = y1; y1 = y2; y2 = t; }
    if (y0 > y1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    if (y0 == y2) { hline(g, x0 < x1 ? x0 : x1, y0, 1 + (x0 > x1 ? x0 : x1) - (x0 < x1 ? x0 : x1), color); return; }

    auto interp = [](int y, int xa, int ya, int xb, int yb) -> int {
        if (y <= ya) return xa;
        if (y >= yb) return xb;
        return xa + (int)((int32_t)(xb - xa) * (y - ya) / (yb - ya));
    };

    for (int y = y0; y <= y2; ++y) {
        int xa = interp(y, x0, y0, x2, y2);
        int xb;
        if (y < y1) xb = interp(y, x0, y0, x1, y1);
        else xb = interp(y, x1, y1, x2, y2);
        if (xa > xb) { int t = xa; xa = xb; xb = t; }
        hline(g, xa, y, xb - xa + 1, color);
    }
}

} // namespace gfxh
