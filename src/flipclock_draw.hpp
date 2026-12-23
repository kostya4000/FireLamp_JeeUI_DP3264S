#pragma once

#include <math.h>
#include <stdint.h>
#include <time.h>
#include "gfx_helpers.hpp"

// Shared split-flap digit rendering used by FlipClockModule and CalendarModule.
namespace flipdraw {

// 5x7 digit glyphs (same shapes as Adafruit glcdfont, only 10 digits).
// Each column byte: bit0 = top row. Defined once in flipclock_draw.cpp.
extern const uint8_t kDigits[10][5];

inline void fillRoundRect(LedFB_GFX* g, int x, int y, int w, int h, int r, uint16_t c){
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int row = 0; row < h; ++row){
        int inset = 0;
        if (row < r) inset = r - row;
        else if (row >= h - r) inset = row - (h - r) + 1;
        gfxh::fillRect(g, x + inset, y + row, w - inset * 2, 1, c);
    }
}

inline void blockRect(LedFB_GFX* g, int x, int y, int w, int h,
                      uint16_t c, int clip0, int clip1){
    int y0 = y, y1 = y + h;
    if (y1 <= clip0 || y0 >= clip1) return;
    if (y0 < clip0) y0 = clip0;
    if (y1 > clip1) y1 = clip1;
    if (y1 > y0) gfxh::fillRect(g, x, y0, w, y1 - y0, c);
}

inline void drawDigitPart(LedFB_GFX* g, uint8_t d, int x, int y, int sc,
                          uint16_t c, int clip0, int clip1){
    const uint8_t* gl = kDigits[d % 10];
    for (int col = 0; col < 5; ++col){
        uint8_t bits = gl[col];
        for (int row = 0; row < 7; ++row){
            if (!(bits & (1u << row))) continue;
            int by = y + row * sc;
            if (by + sc <= clip0 || by >= clip1) continue;
            blockRect(g, x + col * sc, by, sc, sc, c, clip0, clip1);
        }
    }
}

// Old top half folding up towards the hinge: rows compress towards split.
inline void drawTopSqueeze(LedFB_GFX* g, uint8_t d, int x, int y, int sc,
                           uint16_t c, int topH, int split, float k){
    const uint8_t* gl = kDigits[d % 10];
    for (int col = 0; col < 5; ++col){
        uint8_t bits = gl[col];
        for (int row = 0; row < 7; ++row){
            if (!(bits & (1u << row))) continue;
            int ps0 = row * sc;
            if (ps0 >= topH) continue;
            int ps1 = ps0 + sc;
            if (ps1 > topH) ps1 = topH;
            float q0 = topH - (topH - ps0) * k;
            float q1 = topH - (topH - ps1) * k;
            int ya = (int)floorf(q0);
            int yb = (int)ceilf(q1);
            if (yb <= ya) continue;
            blockRect(g, x + col * sc, y + ya, sc, yb - ya, c, y, split);
        }
    }
}

// Falling flap: old top half flipped vertically and growing down from hinge
// over the old bottom half.
inline void drawFlapFall(LedFB_GFX* g, uint8_t d, int x, int y, int sc,
                         uint16_t c, int topH, int bottomH, int split, float f){
    if (f <= 0.0f || topH <= 0 || bottomH <= 0) return;
    const float k = (float)bottomH / (float)topH;
    const uint8_t* gl = kDigits[d % 10];
    for (int col = 0; col < 5; ++col){
        uint8_t bits = gl[col];
        for (int row = 0; row < 7; ++row){
            if (!(bits & (1u << row))) continue;
            int ps0 = row * sc;
            if (ps0 >= topH) continue;
            int ps1 = ps0 + sc;
            if (ps1 > topH) ps1 = topH;
            float r0 = (topH - ps1) * k * f;
            float r1 = (topH - ps0) * k * f;
            int ya = (int)floorf(r0);
            int yb = (int)ceilf(r1);
            if (ya < 0) ya = 0;
            if (yb > bottomH) yb = bottomH;
            if (yb <= ya) continue;
            blockRect(g, x + col * sc, split + ya, sc, yb - ya, c, split, split + bottomH);
        }
    }
}

inline void drawFlippingDigit(LedFB_GFX* g, uint8_t od, uint8_t nd,
                              int x, int y, int sc, uint16_t c,
                              int cardY, int ch, int split, float p){
    const int topH = (split > y) ? (split - y) : 1;
    const int bottomH = (y + 7 * sc > split) ? (y + 7 * sc - split) : 1;
    if (p < 0.5f){
        const float k = 1.0f - p * 2.0f;
        drawDigitPart(g, nd, x, y, sc, c, cardY, split);
        drawTopSqueeze(g, od, x, y, sc, c, topH, split, k);
        drawDigitPart(g, od, x, y, sc, c, split, cardY + ch);
    } else {
        const float f = (p - 0.5f) * 2.0f;
        drawDigitPart(g, nd, x, y, sc, c, cardY, split);
        drawDigitPart(g, od, x, y, sc, c, split, cardY + ch);
        drawFlapFall(g, od, x, y, sc, c, topH, bottomH, split, f);
    }
}

// Layout of the flip cards for the given panel size. `scale` == 0 selects
// the largest automatic size that fits (also for 64x32); 1..8 requests a
// digit pixel scale, clamped down until the clock fits the screen.
struct ClockLayout {
    int n;
    int cw, ch, sc;
    int y, split;
    int cardX[6];
    int digitX[6];
    int digitY;
    int colonX[2];
    int dot;
};

// Per-instance flip animation state (persists between frames).
struct ClockState {
    uint8_t cur[6]{};
    uint8_t from[6]{};
    bool anim{false};
    bool reset{true};
    uint32_t anim_start{0};
};

ClockLayout makeClockLayout(int W, int H, bool seconds, bool date_on, uint8_t scale);
float updateClockState(ClockState& st, const struct tm& t, bool seconds,
                       bool use24h, uint32_t now_ms);
void drawClock(LedFB_GFX* g, const ClockLayout& L, const ClockState& st,
               float phase, bool blink_colon, uint32_t now_ms,
               uint16_t color_txt, uint16_t color_card, uint16_t color_bg,
               int16_t off_x = 0, int16_t off_y = 0);

} // namespace flipdraw
