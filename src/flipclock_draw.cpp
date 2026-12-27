#include "flipclock_draw.hpp"

namespace flipdraw {

const uint8_t kDigits[10][5] = {
    {0x3E, 0x51, 0x49, 0x45, 0x3E},
    {0x00, 0x42, 0x7F, 0x40, 0x00},
    {0x72, 0x49, 0x49, 0x49, 0x46},
    {0x21, 0x41, 0x49, 0x4D, 0x33},
    {0x18, 0x14, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3C, 0x4A, 0x49, 0x49, 0x31},
    {0x41, 0x21, 0x11, 0x09, 0x07},
    {0x36, 0x49, 0x49, 0x49, 0x36},
    {0x46, 0x49, 0x49, 0x29, 0x1E},
};

static constexpr uint32_t FLIP_ANIM_MS = 360;

ClockLayout makeClockLayout(int W, int H, bool seconds, bool date_on, uint8_t scale){
    ClockLayout L{};
    L.n = seconds ? 6 : 4;

    int autoSc;
    if (seconds) autoSc = (W >= 100 && H >= 48) ? 3 : 1;
    else         autoSc = (W >= 100 && H >= 48) ? 4 : 2;
    int sc = scale ? (int)scale : autoSc;
    if (sc < 1) sc = 1;
    if (sc > 8) sc = 8;

    int cw = 0, ch = 0, gapPair = 0, colGap = 0, dot = 0;
    auto metrics = [&](int s){
        cw = 5 * s + (s >= 4 ? 6 : (s == 3 ? 2 : (s == 2 ? 3 : 2)));
        ch = 7 * s + (seconds ? (s >= 3 ? 11 : 5)
                              : (date_on ? (s >= 3 ? 8 : 6) : (s >= 3 ? 16 : 8)));
        gapPair = (s >= 4 ? 3 : (s >= 3 ? 2 : 1));
        colGap = (s >= 3 ? 8 : 9);
        dot = (s >= 4 ? 4 : (s == 3 ? 3 : 2));
    };
    auto fits = [&](int s){
        metrics(s);
        int groupW = 2 * cw + gapPair;
        if (seconds){
            int cg = colGap;
            while (3 * groupW + 2 * cg > W && cg > 2) --cg;
            if (3 * groupW + 2 * cg > W) return false;
        } else {
            int minGap = (cw * 3) / 5;
            if (minGap < 4) minGap = 4;
            if (2 * groupW + minGap > W) return false;
        }
        int avail = H - (date_on ? 12 : 0);
        if (avail < 8) avail = H;
        return ch <= avail;
    };
    while (sc > 1 && !fits(sc)) --sc;
    metrics(sc);

    L.sc = sc;
    L.cw = cw;
    L.ch = ch;
    L.dot = dot;

    if (seconds){
        int groupW = 2 * cw + gapPair;
        int cg = colGap;
        while (3 * groupW + 2 * cg > W && cg > 2) --cg;
        int total = 3 * groupW + 2 * cg;
        int margin = (W - total) / 2;
        if (margin < 0) margin = 0;
        for (int g = 0; g < 3; ++g){
            int gx = margin + g * (groupW + cg);
            L.cardX[g * 2] = gx;
            L.cardX[g * 2 + 1] = gx + cw + gapPair;
        }
        L.colonX[0] = margin + groupW + cg / 2;
        L.colonX[1] = margin + 2 * groupW + cg + cg / 2;
    } else {
        // Center the whole HH:MM block (both groups + colon) instead of
        // pinning hours to the left edge and minutes to the right edge.
        // At small manual scales the old layout left a huge empty middle.
        int groupW = 2 * cw + gapPair;
        int groupGap = (cw * 3) / 5;
        if (groupGap < 4) groupGap = 4;
        if (groupGap < 6 && W >= 100) groupGap = 6;
        if (2 * groupW + groupGap > W) groupGap = W - 2 * groupW;
        if (groupGap < 0) groupGap = 0;
        int total = 2 * groupW + groupGap;
        int margin = (W - total) / 2;
        if (margin < 0) margin = 0;
        L.cardX[0] = margin;
        L.cardX[1] = margin + cw + gapPair;
        int gx2 = margin + groupW + groupGap;
        L.cardX[2] = gx2;
        L.cardX[3] = gx2 + cw + gapPair;
        L.colonX[0] = margin + groupW + (groupGap + 1) / 2;
    }

    int avail = H - (date_on ? 12 : 0);
    if (avail < ch) avail = H;
    L.y = (avail - ch) / 2;
    if (L.y < 0) L.y = 0;
    L.split = L.y + ch / 2;
    L.digitY = L.y + (ch - 7 * sc) / 2;
    if (L.digitY < L.y) L.digitY = L.y;
    for (int i = 0; i < L.n; ++i)
        L.digitX[i] = L.cardX[i] + (cw - 5 * sc) / 2;
    return L;
}

float updateClockState(ClockState& st, const struct tm& t, bool seconds,
                       bool use24h, uint32_t now_ms){
    int hh = t.tm_hour;
    if (!use24h){
        hh %= 12;
        if (hh == 0) hh = 12;
    }
    uint8_t target[6] = {
        (uint8_t)(hh / 10), (uint8_t)(hh % 10),
        (uint8_t)(t.tm_min / 10), (uint8_t)(t.tm_min % 10),
        (uint8_t)(t.tm_sec / 10), (uint8_t)(t.tm_sec % 10)
    };
    const int n = seconds ? 6 : 4;
    if (st.reset){
        memcpy(st.cur, target, n);
        memcpy(st.from, target, n);
        st.anim = false;
        st.reset = false;
    } else {
        bool changed = false;
        for (int i = 0; i < n; ++i)
            if (st.cur[i] != target[i]){ changed = true; break; }
        if (changed){
            memcpy(st.from, st.cur, n);
            memcpy(st.cur, target, n);
            st.anim_start = now_ms;
            st.anim = true;
        } else if (st.anim && now_ms - st.anim_start >= FLIP_ANIM_MS){
            st.anim = false;
        }
        // If the display length changed (seconds toggled), refresh cleanly.
        for (int i = 0; i < n; ++i){
            if (st.cur[i] > 9){ st.cur[i] = target[i]; st.from[i] = target[i]; }
        }
    }

    float phase = 1.0f;
    if (st.anim){
        uint32_t el = now_ms - st.anim_start;
        if (el >= FLIP_ANIM_MS) st.anim = false;
        else phase = (float)el / (float)FLIP_ANIM_MS;
    }
    return phase;
}

void drawClock(LedFB_GFX* g, const ClockLayout& L, const ClockState& st,
               float phase, bool blink_colon, uint32_t now_ms,
               uint16_t color_txt, uint16_t color_card, uint16_t color_bg,
               int16_t off_x, int16_t off_y){
    if (!g) return;
    int y = L.y + off_y;
    int split = L.split + off_y;
    int digitY = L.digitY + off_y;
    const int radius = (L.sc >= 3) ? 2 : 1;
    for (int i = 0; i < L.n; ++i){
        const int cx = L.cardX[i] + off_x;
        const int dx = L.digitX[i] + off_x;
        fillRoundRect(g, cx, y, L.cw, L.ch, radius, color_card);
        if (st.anim && st.from[i] != st.cur[i])
            drawFlippingDigit(g, st.from[i], st.cur[i], dx, digitY, L.sc,
                              color_txt, y, L.ch, split, phase);
        else
            drawDigitPart(g, st.cur[i], dx, digitY, L.sc,
                          color_txt, y, y + L.ch);
        gfxh::hline(g, cx, split, L.cw, color_bg);
    }

    const int dots = (L.n > 4) ? 2 : 1;
    const int ds = L.dot;
    if (!blink_colon || ((now_ms / 1000U) & 1U) == 0){
        for (int i = 0; i < dots; ++i){
            const int cx = L.colonX[i] + off_x - ds / 2;
            const int y1 = y + L.ch * 3 / 8;
            const int y2 = y + L.ch * 5 / 8;
            gfxh::fillRect(g, cx, y1 - ds / 2, ds, ds, color_txt);
            gfxh::fillRect(g, cx, y2 - ds / 2, ds, ds, color_txt);
        }
    }
}

} // namespace flipdraw
