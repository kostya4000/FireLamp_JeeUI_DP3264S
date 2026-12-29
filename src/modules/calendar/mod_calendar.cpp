#include "mod_calendar.hpp"
#include "calendar_font.hpp"
#include <time.h>
#include <string.h>
#include <math.h>
#include <string>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "log.h"
#include "gfx_helpers.hpp"
#include "flipclock_draw.hpp"
#include "clib/u8g2.h"
#include "date_format.hpp"
#include "EmbUI.h"
#include "embuifs.hpp"
#include "../pixelclock/weather/weather.h"

static constexpr const char* T_cal_24h    = "use24h";
static constexpr const char* T_cal_blink  = "blink_colon";
static constexpr const char* T_cal_auto   = "holiday_auto";
static constexpr const char* T_cal_text   = "holiday_text";
static constexpr const char* T_cal_dpx    = "date_pos_x";
static constexpr const char* T_cal_dpy    = "date_pos_y";
static constexpr const char* T_cal_font   = "text_font";
static constexpr const char* T_cal_mode   = "mode";
static constexpr const char* T_cal_lat    = "lat";
static constexpr const char* T_cal_lon    = "lon";
static constexpr const char* T_cal_scene  = "lunar_scene";
static constexpr const char* T_cal_aint   = "auto_interval";
static constexpr const char* T_cal_adur   = "auto_duration";

static constexpr uint16_t COL_WHITE = 0xFFFF;
static constexpr uint16_t COL_SOFT  = 0xADB9; // light blue-gray text/lines
static constexpr uint16_t COL_RED   = 0xF800;
static constexpr uint16_t COL_BLUE  = 0x04FF; // today outline / rain drops
static constexpr uint16_t COL_YELLOW= 0xFFE0;
static constexpr uint16_t COL_ORANGE= 0xFC60;
// Moon palette sampled from the reference artwork:
// white-blue highlight #e0f4fa, light blue #98bddf, crater blue #3c5e85,
// dark navy shadow #05111f.
static constexpr uint16_t COL_MOON_HI    = 0xE7BF; // (230,246,255)
static constexpr uint16_t COL_MOON_LIGHT = 0x9DFC; // (156,190,230)
static constexpr uint16_t COL_MOON_MID   = 0x3AF0; // (57,93,131)
static constexpr uint16_t COL_MOON_DARK  = 0x0884; // (8,16,33)
static constexpr uint16_t COL_MOON_DARK2 = 0x08A5; // (8,20,41)
static constexpr uint16_t COL_ANIM_CLOUD_BLUE = 0x54BF;
static constexpr uint16_t COL_ANIM_CLOUD_DARK = 0x2A4D;
static constexpr uint16_t COL_ANIM_WATER = 0x08C7;
static constexpr uint16_t COL_ANIM_PURPLE = 0x300A;
static constexpr double CAL_PI = 3.14159265358979323846;

// Layout on 128x64 (matches the 176x88 reference scaled by 8/11):
// left panel x=0..52, solid divider x=53, right panel x=54..127.
static constexpr int LEFT_W   = 53;
static constexpr int DIV_X    = 53;
static constexpr int RIGHT_X  = 54;
static constexpr int RIGHT_W  = 128 - RIGHT_X; // 74
static constexpr int CAL_X    = 58;            // first calendar column
static constexpr int CAL_PITCH= 10;            // 7 columns: 58..127
static constexpr int DAY_Y    = 21;            // first week row
static constexpr int TICK_X   = 58;
static constexpr int TICK_W   = 70;            // x=58..127

// Lazy U8g2 canvas used only when a built-in font is selected (text zones:
// title, date, weekdays, holiday ticker). Calendar digits/clock stay pixel.
static constexpr int TXT_MASK_W = 600;
static constexpr int TXT_MASK_H = 8;
static constexpr uint8_t FONT_PIXEL = 255;

static const char* const kMonRu[12] = {
    "Январь", "Февраль", "Март", "Апрель", "Май", "Июнь",
    "Июль", "Август", "Сентябрь", "Октябрь", "Ноябрь", "Декабрь"
};
static const char* const kMonEn[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};
static const char* const kMonthShortRu[12] = {
    "янв", "фев", "мар", "апр", "мая", "июн",
    "июл", "авг", "сен", "окт", "ноя", "дек"
};
static const char* const kMonthShortEn[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};
static const char* const kWdShortRu[7] = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
static const char* const kWdShortEn[7] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
static const char* const kWdHeadRu[7] = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"};
static const char* const kWdHeadEn[7] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};

// Red days (weekends + holidays/transfers) from calend.ru/work for 2026/2027.
static const uint32_t kCalRedMasks[2][12] = {
    {0x418307FFu, 0x087060C1u, 0x183061C1u, 0x03060C18u, 0x60C18707u, 0x0C183860u,
     0x03060C18u, 0x3060C183u, 0x060C1830u, 0x4183060Cu, 0x183060C9u, 0x460C1830u},
    {0x60C183FFu, 0x0C703060u, 0x0C1830E0u, 0x0183060Cu, 0x3060C387u, 0x060C3830u,
     0x4183060Cu, 0x183060C1u, 0x03060C18u, 0x60C18306u, 0x0C183078u, 0x43060C18u},
};

// 4x7 digits for the clock (column bytes, bit0 = top row); stretched to 17 px.
static const uint8_t kDigits3x5[10][3] = {
    {0x1F, 0x11, 0x1F}, {0x12, 0x1F, 0x10}, {0x1D, 0x15, 0x17},
    {0x15, 0x15, 0x1F}, {0x07, 0x04, 0x1F}, {0x17, 0x15, 0x1D},
    {0x1F, 0x15, 0x1D}, {0x01, 0x01, 0x1F}, {0x1F, 0x15, 0x1F},
    {0x17, 0x15, 0x1F},
};

// 4x7 digits (column bytes, bit0 = top row) stretched to 9 px for current temp.
static const uint8_t kTallDigits[10][4] = {
    {0x3E, 0x41, 0x41, 0x7F}, {0x00, 0x42, 0x7F, 0x40}, {0x62, 0x51, 0x49, 0x47},
    {0x22, 0x49, 0x49, 0x7F}, {0x1C, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x79},
    {0x3E, 0x49, 0x49, 0x71}, {0x01, 0x71, 0x09, 0x07}, {0x36, 0x49, 0x49, 0x7F},
    {0x06, 0x49, 0x49, 0x7F},
};

namespace {

static int weekdayMon(int y, int m, int d){
    static const uint8_t t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) --y;
    int wd = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7; // 0=Sunday
    return (wd + 6) % 7;                                          // 0=Monday
}

static int daysInMonth(int y, int m){
    static const uint8_t d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2){
        bool leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
        return leap ? 29 : 28;
    }
    return d[m - 1];
}

static bool fixedHoliday(int m, int d){
    if (m == 1 && d <= 8) return true;
    if (m == 2 && d == 23) return true;
    if (m == 3 && d == 8) return true;
    if (m == 5 && d == 1) return true;
    if (m == 5 && d == 9) return true;
    if (m == 6 && d == 12) return true;
    if (m == 11 && d == 4) return true;
    return false;
}

static bool isRedDay(int y, int m, int d){
    int idx = y - 2026;
    if (idx == 0 || idx == 1)
        return (kCalRedMasks[idx][m - 1] >> (d - 1)) & 1u;
    if (fixedHoliday(m, d)) return true;
    return weekdayMon(y, m, d) >= 5;
}

// ---------------------------------------------------------------------------
// Compact pixel font (calendar_font.hpp)
// ---------------------------------------------------------------------------

static const char* nextCodepoint(const char* p, uint32_t& cp){
    unsigned char c = (unsigned char)*p++;
    if (c < 0x80){ cp = c; return p; }
    uint32_t v;
    int n;
    if ((c & 0xE0) == 0xC0){ v = c & 0x1F; n = 1; }
    else if ((c & 0xF0) == 0xE0){ v = c & 0x0F; n = 2; }
    else if ((c & 0xF8) == 0xF0){ v = c & 0x07; n = 3; }
    else { cp = '?'; return p; }
    while (n-- && *p){
        if (((unsigned char)*p & 0xC0) != 0x80) break;
        v = (v << 6) | ((unsigned char)*p++ & 0x3F);
    }
    cp = v;
    return p;
}

static uint32_t glyphForCp(uint32_t cp){
    if (cp >= 0x20 && cp <= 0x7E) return calfont::kAscii[cp - 0x20];
    if (cp >= 0x410 && cp <= 0x42F) return calfont::kCyrUp[cp - 0x410];
    if (cp == 0x401) return calfont::kCyrUp[32];
    if (cp >= 0x430 && cp <= 0x44F) return calfont::kCyrLow[cp - 0x430];
    if (cp == 0x451) return calfont::kCyrLow[32];
    if (cp == 0xAB) return calfont::kAscii['<' - 0x20];
    if (cp == 0xBB) return calfont::kAscii['>' - 0x20];
    if (cp == 0x2013 || cp == 0x2014) return calfont::kAscii['-' - 0x20];
    if (cp == 0x2026) return calfont::kAscii['.' - 0x20];
    if (cp == 0x2018 || cp == 0x2019) return calfont::kAscii['\'' - 0x20];
    if (cp == 0x201C || cp == 0x201D) return calfont::kAscii['"' - 0x20];
    if (cp == 0xA0) return calfont::kAscii[' ' - 0x20];
    return calfont::kAscii['?' - 0x20];
}

static int glyphWidth(uint32_t bits){ return (int)((bits >> 25) & 7u); }

static int textWidth(const char* s){
    int x = 0;
    const char* p = s;
    uint32_t cp;
    while (p && *p){
        p = nextCodepoint(p, cp);
        if (cp == ' ') x += 2;
        else x += glyphWidth(glyphForCp(cp)) + 1;
    }
    return x > 0 ? x - 1 : 0;
}

// Draw UTF-8 text with optional horizontal clipping [clip0..clip1].
static int drawText(LedFB_GFX* g, int x, int y, const char* s, uint16_t color,
                    int clip0 = 0, int clip1 = 127){
    int cx = x;
    const char* p = s;
    uint32_t cp;
    while (p && *p){
        p = nextCodepoint(p, cp);
        if (cp == ' '){ cx += 2; continue; }
        uint32_t bits = glyphForCp(cp);
        int w = glyphWidth(bits);
        if (!w) w = 1;
        for (int r = 0; r < 5; ++r){
            uint32_t row = (bits >> (r * 5)) & 0x1Fu;
            for (int c = 0; c < w; ++c){
                if (row & (1u << c)){
                    int px = cx + c;
                    if (px >= clip0 && px <= clip1)
                        gfxh::px(g, px, y + r, color);
                }
            }
        }
        cx += w + 1;
    }
    return cx - x - 1;
}

// ---------------------------------------------------------------------------
// Drawing helpers
// ---------------------------------------------------------------------------
// 3x5 pixel font stretched vertically 2x (3x10), e.g. day length "6ч 42м".
static void drawTextTall(LedFB_GFX* g, int x, int y, const char* s, uint16_t color){
    int cx = x;
    const char* p = s;
    uint32_t cp;
    while (p && *p){
        p = nextCodepoint(p, cp);
        if (cp == ' '){ cx += 2; continue; }
        uint32_t bits = glyphForCp(cp);
        int w = glyphWidth(bits);
        for (int r = 0; r < 5; ++r){
            uint32_t row = (bits >> (r * 5)) & 0x1Fu;
            for (int c = 0; c < w; ++c)
                if (row & (1u << c)) gfxh::fillRect(g, cx + c, y + r * 2, 1, 2, color);
        }
        cx += w + 1;
    }
}

// ---------------------------------------------------------------------------
// Built-in U8g2 font helpers (optional text font)
// ---------------------------------------------------------------------------

static int utf8Len(const char* s){
    int n = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p)
        if ((*p & 0xC0) != 0x80) ++n;
    return n;
}

// Built-in font offered by the module: 0 = X11 5x8 (Cyrillic).
static void ensureTextMask(std::unique_ptr<Arduino_Canvas_Mono>& mask){
    if (mask) return;
    mask = std::make_unique<Arduino_Canvas_Mono>(TXT_MASK_W, TXT_MASK_H, nullptr);
    if (mask->begin()){
        mask->setTextWrap(false);
        mask->setUTF8Print(true);
    } else {
        mask.reset();
    }
}

// Render one UTF-8 string into the mono canvas and return its horizontal ink
// bounds (inkX..inkX+inkW-1). Returns false if nothing was drawn.
static bool renderBuiltinText(Arduino_Canvas_Mono* mask, uint8_t fi, const char* s,
                              int& inkX, int& inkW){
    inkX = 0; inkW = 0;
    if (!mask || !s) return false;
    mask->fillScreen(0);
    mask->setFont(u8g2_font_5x8_t_cyrillic);
    mask->setTextColor(0xFFFF);
    mask->setCursor(0, TXT_MASK_H - 1);
    mask->print(s);
    const uint8_t* fb = mask->getFramebuffer();
    if (!fb) return false;
    const int bw = (TXT_MASK_W + 7) / 8;
    int lim = utf8Len(s) * 8 + 16;
    if (lim > TXT_MASK_W) lim = TXT_MASK_W;
    int minx = TXT_MASK_W, maxx = -1;
    for (int x = 0; x < lim; ++x){
        bool any = false;
        for (int y = 0; y < TXT_MASK_H; ++y){
            if (fb[y * bw + (x >> 3)] & (0x80 >> (x & 7))){ any = true; break; }
        }
        if (any){ if (x < minx) minx = x; maxx = x; }
    }
    if (maxx < 0) return false;
    inkX = minx;
    inkW = maxx - minx + 1;
    return true;
}

static void blitMonoRegion(LedFB_GFX* g, const uint8_t* fb, int srcX, int srcY,
                           int w, int h, int dstX, int dstY, uint16_t color,
                           int clipX0, int clipX1){
    if (!g || !fb) return;
    const int bw = (TXT_MASK_W + 7) / 8;
    for (int j = 0; j < h; ++j){
        int sy = srcY + j;
        if (sy < 0 || sy >= TXT_MASK_H) continue;
        const uint8_t* row = fb + sy * bw;
        for (int i = 0; i < w; ++i){
            int sx = srcX + i;
            if (sx < 0 || sx >= TXT_MASK_W) continue;
            int dx = dstX + i;
            if (dx < clipX0 || dx > clipX1) continue;
            if (row[sx >> 3] & (0x80 >> (sx & 7)))
                gfxh::px(g, dx, dstY + j, color);
        }
    }
}


static void roundRectOutline(LedFB_GFX* g, int x, int y, int w, int h, int r, uint16_t c){
    if (w < 3 || h < 3) return;
    gfxh::hline(g, x + r, y, w - 2 * r, c);
    gfxh::hline(g, x + r, y + h - 1, w - 2 * r, c);
    gfxh::vline(g, x, y + r, h - 2 * r, c);
    gfxh::vline(g, x + w - 1, y + r, h - 2 * r, c);
    if (r > 0){
        gfxh::px(g, x + 1, y + 1, c);
        gfxh::px(g, x + w - 2, y + 1, c);
        gfxh::px(g, x + 1, y + h - 2, c);
        gfxh::px(g, x + w - 2, y + h - 2, c);
    }
}

// Big clock digit: 5x7 glyph scaled x2 and stretched to 17 px height.
static void drawClockDigit(LedFB_GFX* g, uint8_t d, int x, int y, uint16_t c){
    static const uint8_t rowh[7] = {2, 3, 2, 2, 3, 2, 3}; // sum 17
    const uint8_t* gl = flipdraw::kDigits[d % 10];
    int yy = y;
    for (int r = 0; r < 7; ++r){
        for (int col = 0; col < 5; ++col)
            if (gl[col] & (1u << r))
                gfxh::fillRect(g, x + col * 2, yy, 2, rowh[r], c);
        yy += rowh[r];
    }
}

static void drawSmall3x5(LedFB_GFX* g, uint8_t d, int x, int y, uint16_t c){
    const uint8_t* gl = kDigits3x5[d % 10];
    for (int col = 0; col < 3; ++col){
        uint8_t bits = gl[col];
        for (int row = 0; row < 5; ++row)
            if (bits & (1u << row)) gfxh::px(g, x + col, y + row, c);
    }
}

// Tall 4x9 digits for current temperature (right aligned to xright).
static void drawTallDigit(LedFB_GFX* g, uint8_t d, int x, int y, uint16_t c){
    static const uint8_t rowh[7] = {1, 1, 2, 1, 1, 2, 1}; // sum 9
    const uint8_t* gl = kTallDigits[d % 10];
    int yy = y;
    for (int r = 0; r < 7; ++r){
        for (int col = 0; col < 4; ++col)
            if (gl[col] & (1u << r))
                gfxh::fillRect(g, x + col, yy, 1, rowh[r], c);
        yy += rowh[r];
    }
}

static void drawTempCurrent(LedFB_GFX* g, int xright, int y, int val, uint16_t c){
    bool neg = val < 0;
    if (val < -99) val = -99;
    if (val > 99) val = 99;
    int av = neg ? -val : val;
    int nd = (av >= 10) ? 2 : 1;
    int w = (neg ? 3 : 0) + nd * 4 + (nd - 1) + 1 + 3;
    int x = xright - w + 1;
    if (neg){
        gfxh::fillRect(g, x, y + 4, 2, 1, c);
        x += 3;
    }
    if (av >= 10){
        drawTallDigit(g, (uint8_t)(av / 10), x, y, c);
        x += 5;
    }
    drawTallDigit(g, (uint8_t)(av % 10), x, y, c);
    x += 4 + 1;
    // 3x3 degree ring
    gfxh::px(g, x, y, c);     gfxh::px(g, x + 1, y, c);     gfxh::px(g, x + 2, y, c);
    gfxh::px(g, x, y + 1, c);                               gfxh::px(g, x + 2, y + 1, c);
    gfxh::px(g, x, y + 2, c); gfxh::px(g, x + 1, y + 2, c); gfxh::px(g, x + 2, y + 2, c);
}

// Tiny 3x5 high/low temperature, right aligned to x=51, degree dot at x=52.
static void drawTempSmall(LedFB_GFX* g, int y, int val, uint16_t c){
    bool neg = val < 0;
    if (val < -99) val = -99;
    if (val > 99) val = 99;
    int av = neg ? -val : val;
    int digitsW = (av >= 10) ? 7 : 3;
    int w = digitsW + (neg ? 3 : 0);
    int x = 51 - w + 1;
    if (neg){
        gfxh::fillRect(g, x, y + 2, 2, 1, c);
        x += 3;
    }
    if (av >= 10){
        drawSmall3x5(g, (uint8_t)(av / 10), x, y, c);
        x += 4;
    }
    drawSmall3x5(g, (uint8_t)(av % 10), x, y, c);
    gfxh::px(g, 52, y, c); // degree dot at the top-right of the number
}

// Outlined cloud (17x9): white outline, black interior (drawn over the sun).
static const char* const kCloudShape[9] = {
    "....#####........",
    "...#.....#.......",
    "..#.......#......",
    ".#.........#.....",
    "#...........##...",
    "#.............#..",
    "#.............#..",
    ".#...........#...",
    "..###########...."
};

static void drawBigCloud(LedFB_GFX* g, int x, int y, uint16_t c){
    for (int r = 0; r < 9; ++r){
        const char* row = kCloudShape[r];
        int l = -1, rr = -1;
        for (int i = 0; i < 17; ++i)
            if (row[i] == '#'){ if (l < 0) l = i; rr = i; }
        if (l < 0) continue;
        for (int i = l; i <= rr; ++i)
            gfxh::px(g, x + i, y + r, row[i] == '#' ? c : 0);
    }
}

static void drawBigSun(LedFB_GFX* g, int cx, int cy, uint16_t c){
    // filled round core 5x5
    gfxh::hline(g, cx, cy - 2, 1, c);
    gfxh::hline(g, cx - 1, cy - 1, 3, c);
    gfxh::hline(g, cx - 2, cy, 5, c);
    gfxh::hline(g, cx - 1, cy + 1, 3, c);
    gfxh::hline(g, cx, cy + 2, 1, c);
    // rays
    gfxh::px(g, cx, cy - 4, c);
    gfxh::px(g, cx, cy + 4, c);
    gfxh::px(g, cx - 4, cy, c);
    gfxh::px(g, cx + 4, cy, c);
    gfxh::px(g, cx - 3, cy - 3, c);
    gfxh::px(g, cx + 3, cy - 3, c);
    gfxh::px(g, cx - 3, cy + 3, c);
    gfxh::px(g, cx + 3, cy + 3, c);
}

static void drawBigMoon(LedFB_GFX* g, int cx, int cy, uint16_t c){
    gfxh::fillCircle(g, cx, cy, 5, c);
    gfxh::fillCircle(g, cx + 2, cy - 1, 4, 0);
}

// Weather icon in the left box x=2..24, y=34..48.
static void drawWeatherIcon(LedFB_GFX* g, int id, bool night){
    if (id == 800){                         // clear
        if (night) drawBigMoon(g, 13, 40, COL_SOFT);
        else drawBigSun(g, 13, 40, COL_YELLOW);
    } else if (id >= 300 && id < 600){      // rain / drizzle
        drawBigCloud(g, 2, 35, COL_WHITE);
        gfxh::vline(g, 6, 45, 3, COL_BLUE);
        gfxh::vline(g, 11, 46, 3, COL_BLUE);
        gfxh::vline(g, 16, 45, 3, COL_BLUE);
    } else if (id == 801 || id == 802){     // partly cloudy
        drawBigSun(g, 18, 38, COL_YELLOW);
        drawBigCloud(g, 2, 38, COL_WHITE);
    } else {
        drawBigCloud(g, 3, 37, COL_WHITE);  // overcast / other
    }
}

static void drawWeather(LedFB_GFX* g, bool valid, int id, bool night,
                        float temp, float tmin, float tmax){
    drawWeatherIcon(g, valid ? id : 801, night);
    if (valid){
        drawTempCurrent(g, 35, 37, (int)lroundf(temp), COL_WHITE);
        // red up triangle 4x4 at x=37..40, y=36..39
        gfxh::px(g, 38, 36, COL_RED);
        gfxh::px(g, 38, 37, COL_RED); gfxh::px(g, 39, 37, COL_RED);
        gfxh::hline(g, 37, 38, 3, COL_RED);
        gfxh::hline(g, 37, 39, 4, COL_RED);
        drawTempSmall(g, 36, (int)lroundf(tmax), COL_RED);
        // blue down triangle 4x4 at x=37..40, y=43..46
        gfxh::hline(g, 37, 43, 4, COL_BLUE);
        gfxh::hline(g, 37, 44, 3, COL_BLUE);
        gfxh::px(g, 38, 45, COL_BLUE); gfxh::px(g, 39, 45, COL_BLUE);
        gfxh::px(g, 38, 46, COL_BLUE);
        drawTempSmall(g, 42, (int)lroundf(tmin), COL_BLUE);
    }
}


// ---------------------------------------------------------------------------
// Lunar Clock variant (mode 1)
// ---------------------------------------------------------------------------

struct AstroData {
    float phase;       // lunar phase 0=new, 0.25=waxing quarter, 0.5=full, 0.75=waning quarter
    int illum;          // illuminated disk, percent
    int sunrise;        // local minutes since midnight
    int sunset;
    int dayLen;         // minutes
    bool hasSun;
    bool polarDay;
};

static AstroData computeAstro(time_t now, const struct tm& t, float lat, float lon){
    AstroData a{};
    const float TAU_LUNAR = 2.0 * CAL_PI;
    float ph = fmodf(((double)now - 947182440.0) / (29.530588853 * 86400.0), 1.0);
    if (ph < 0.0) ph += 1.0;
    a.phase = ph;
    a.illum = (int)lroundf((1.0 - cosf(TAU_LUNAR * ph)) * 50.0);

    // local timezone offset in minutes (works for the current date/DST)
    struct tm gt;
    gmtime_r(&now, &gt);
    int tz = (t.tm_hour * 60 + t.tm_min) - (gt.tm_hour * 60 + gt.tm_min);
    int dd = t.tm_yday - gt.tm_yday;
    if (dd > 180) dd -= 365;
    else if (dd < -180) dd += 365;
    tz += dd * 1440;

    const float latR = (double)lat * CAL_PI / 180.0;
    const float g = TAU_LUNAR * (double)t.tm_yday / 365.0;
    const float eq = 229.18 * (0.000075 + 0.001868 * cosf(g) - 0.032077 * sinf(g)
                                - 0.014615 * cosf(2 * g) - 0.040849 * sinf(2 * g));
    const float dec = 0.006918 - 0.399912 * cosf(g) + 0.070257 * sinf(g)
                       - 0.006758 * cosf(2 * g) + 0.000907 * sinf(2 * g)
                       - 0.002697 * cosf(3 * g) + 0.00148 * sinf(3 * g);
    const float cosha = (cosf(90.833 * CAL_PI / 180.0) - sinf(latR) * sinf(dec)) /
                         (cosf(latR) * cosf(dec));
    if (cosha >= 1.0f || cosha <= -1.0f){
        a.polarDay = (cosha <= -1.0f);
        a.dayLen = a.polarDay ? 1440 : 0;
        return a; // hasSun = false
    }
    const float ha = acosf(cosha) * 180.0 / CAL_PI;
    float sr = 720.0 - 4.0 * ((double)lon + ha) - eq + tz;
    float ss = 720.0 - 4.0 * ((double)lon - ha) - eq + tz;
    while (sr < 0.0) sr += 1440.0;
    while (sr >= 1440.0) sr -= 1440.0;
    while (ss < 0.0) ss += 1440.0;
    while (ss >= 1440.0) ss -= 1440.0;
    a.sunrise = (int)lroundf(sr) % 1440;
    a.sunset = (int)lroundf(ss) % 1440;
    a.dayLen = (int)lroundf(8.0 * ha);
    a.hasSun = true;
    return a;
}

// Packed 25x25 (2 bits per pixel) lunar surface brightness map for the big
// moon (r=12): 3 = white-blue highland, 2 = light blue, 1 = crater/terminator
// blue. Extracted from the reference artwork; shadow side is mirrored.
static const uint8_t MOON_SHADE[25][7] = {
    {0x00,0x00,0x00,0x03,0x00,0x00,0x00},
    {0x00,0x00,0xFF,0x5A,0x01,0x00,0x00},
    {0x00,0xF0,0xBF,0xF6,0x3F,0x00,0x00},
    {0x00,0xFC,0xAF,0xE5,0xFF,0x00,0x00},
    {0x00,0xFF,0x6B,0xA5,0xFF,0x03,0x00},
    {0xC0,0xBF,0x6A,0xA5,0xFA,0x0F,0x00},
    {0xF0,0xAF,0x6A,0xA6,0xEA,0x3F,0x00},
    {0xF0,0x9B,0x6A,0xA7,0x9A,0x3F,0x00},
    {0xFC,0x5B,0x5A,0x96,0x96,0xFF,0x00},
    {0xFC,0x6B,0xAE,0xEA,0xA6,0xFF,0x00},
    {0xFC,0xAB,0x9A,0x9A,0xAA,0xFF,0x00},
    {0xFC,0xFE,0xDA,0x9E,0xFE,0xFE,0x00},
    {0x7D,0xFA,0x9A,0x9B,0xBE,0xF6,0x01},
    {0xBC,0xD5,0x9B,0x9A,0x5F,0xF9,0x00},
    {0xFC,0xB9,0x9A,0x9A,0xBA,0xFD,0x00},
    {0xFC,0x7F,0x6A,0xA6,0xF6,0xFF,0x00},
    {0xFC,0x6F,0xA9,0xAA,0xE5,0xFF,0x00},
    {0xF0,0x6F,0xF9,0xBF,0xE5,0x3F,0x00},
    {0xF0,0xBF,0xBE,0xF9,0xFA,0x3F,0x00},
    {0xC0,0xFF,0xBF,0xF9,0xFF,0x0F,0x00},
    {0x00,0xFF,0xBF,0xF5,0xFF,0x03,0x00},
    {0x00,0xFC,0xFF,0xDA,0xFF,0x00,0x00},
    {0x00,0xF0,0xFF,0x5A,0x3F,0x00,0x00},
    {0x00,0x00,0xFF,0xAF,0x01,0x00,0x00},
    {0x00,0x00,0x00,0x03,0x00,0x00,0x00},
};

static uint16_t animLerp(uint16_t a, uint16_t b, float t);

// Pixel moon: phase terminator as a half-ellipse, left or right illuminated.
// For the big animated moon (nowms != 0) both the lit and dark sides get a
// travelling wave/перелив; mini phase icons keep the static palette.
static void drawMoonShape(LedFB_GFX* g, int cx, int cy, int r,
                          bool leftLit, float k, uint32_t nowms = 0){
    const bool anim = (r == 12 && nowms != 0);
    const float tt = nowms * 0.001f;
    const float dir = leftLit ? -1.0f : 1.0f;
    for (int dy = -r; dy <= r; ++dy){
        for (int dx = -r; dx <= r; ++dx){
            int d2 = dx * dx + dy * dy;
            if (d2 > r * r) continue;
            float yy = sqrtf((double)(r * r - dy * dy)) / (double)r;
            float nx = (double)dx / (double)r;
            bool lit = leftLit ? (nx <= k * yy) : (nx >= -k * yy);

            // sample the shaded surface map (scaled for mini phase icons)
            int ix = dx + 12, iy = dy + 12;
            if (r != 12){
                float sc = 12.0f / (float)r;
                ix = (int)lroundf(dx * sc) + 12;
                iy = (int)lroundf(dy * sc) + 12;
                if (ix < 0) ix = 0; else if (ix > 24) ix = 24;
                if (iy < 0) iy = 0; else if (iy > 24) iy = 24;
            }
            int level = (MOON_SHADE[iy][ix >> 2] >> ((ix & 3) * 2)) & 3;
            if (level == 0) level = 1;

            uint16_t c;
            if (lit){
                if (r == 12){
                    // soften the terminator edge (2 px) into light/crater blue
                    float margin = leftLit ? (k * yy - nx) : (nx + k * yy);
                    if (margin < 0.09f) level = 1;
                    else if (margin < 0.22f && level > 2) level = 2;
                }
                c = (level == 3) ? COL_MOON_HI
                    : (level == 2 ? COL_MOON_LIGHT : COL_MOON_MID);
            } else {
                c = (level >= 2) ? COL_MOON_DARK2 : COL_MOON_DARK;
            }
            if (anim){
                // running diagonal wave with a slow secondary ripple
                float s = sinf((dx * 0.58f + dy * 0.30f) * dir - tt * 4.6f
                               + 0.55f * sinf(dy * 0.45f + tt * 1.7f));
                if (lit){
                    uint16_t hi = (level >= 2) ? COL_MOON_HI : COL_MOON_LIGHT;
                    uint16_t lo = (level >= 2) ? COL_MOON_LIGHT : COL_MOON_MID;
                    c = (s >= 0.0f) ? animLerp(c, hi, s * 0.55f)
                                    : animLerp(c, lo, -s * 0.45f);
                } else {
                    uint16_t hi = (level >= 2) ? COL_MOON_MID : COL_MOON_DARK2;
                    uint16_t lo = (level >= 2) ? COL_MOON_DARK2 : COL_MOON_DARK;
                    c = (s >= 0.0f) ? animLerp(c, hi, s * 0.40f)
                                    : animLerp(c, lo, -s * 0.45f);
                }
            }
            gfxh::px(g, cx + dx, cy + dy, c);
        }
    }
}

static void drawTallTime(LedFB_GFX* g, int x, int y, int hh, int mm, uint16_t c){
    drawTallDigit(g, (uint8_t)(hh / 10), x, y, c);
    drawTallDigit(g, (uint8_t)(hh % 10), x + 5, y, c);
    gfxh::fillRect(g, x + 10, y + 2, 2, 2, c);
    gfxh::fillRect(g, x + 10, y + 5, 2, 2, c);
    drawTallDigit(g, (uint8_t)(mm / 10), x + 13, y, c);
    drawTallDigit(g, (uint8_t)(mm % 10), x + 18, y, c);
}

static __attribute__((noinline)) bool drawBuiltinCentered(LedFB_GFX* g, Arduino_Canvas_Mono* mask, uint8_t fi,
                                const char* s, int x0, int w, int y, uint16_t c,
                                int clip0 = 0, int clip1 = 127){
    if (!mask || fi == FONT_PIXEL) return false;
    int ix, iw;
    if (!renderBuiltinText(mask, fi, s, ix, iw)) return false;
    int x = x0 + (w - iw) / 2;
    blitMonoRegion(g, mask->getFramebuffer(), ix, 0, iw, TXT_MASK_H, x, y, c, clip0, clip1);
    return true;
}

static void drawLunarTime(LedFB_GFX* g, Arduino_Canvas_Mono* mask, uint8_t font,
                          int xb, int w, int xp, int mins, uint16_t c){
    char tb[8];
    snprintf(tb, sizeof(tb), "%02d:%02d", mins / 60, mins % 60);
    if (!drawBuiltinCentered(g, mask, font, tb, xb, w, 49, c))
        drawTallTime(g, xp, 49, mins / 60, mins % 60, c);
}

// ---------------------------------------------------------------------------
// Animated Lunar Clock scenes (sunrise, sunset, moon + drifting clouds)
// ---------------------------------------------------------------------------

static constexpr int ANIM_X0 = 60;
static constexpr int ANIM_X1 = 127;
static constexpr int ANIM_Y0 = 2;
static constexpr int ANIM_Y1 = 34;

static uint16_t animScale(uint16_t c, int num){
    int r = ((c >> 11) & 31) * num / 255;
    int g = ((c >> 5) & 63) * num / 255;
    int b = (c & 31) * num / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static uint16_t animLerp(uint16_t a, uint16_t b, float t){
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    int r = (int)lroundf(((a >> 11) & 31) * (1.0f - t) + ((b >> 11) & 31) * t);
    int g = (int)lroundf(((a >> 5) & 63) * (1.0f - t) + ((b >> 5) & 63) * t);
    int bl = (int)lroundf((a & 31) * (1.0f - t) + (b & 31) * t);
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

static void animPx(LedFB_GFX* g, int x, int y, uint16_t c,
                   int x0, int y0, int x1, int y1){
    if (x < x0 || x > x1 || y < y0 || y > y1) return;
    gfxh::px(g, x, y, c);
}

static void animHLine(LedFB_GFX* g, int x, int y, int w, uint16_t c,
                      int x0, int y0, int x1, int y1){
    if (y < y0 || y > y1) return;
    int a = x < x0 ? x0 : x;
    int b = x + w - 1;
    if (b > x1) b = x1;
    if (b >= a) gfxh::hline(g, a, y, b - a + 1, c);
}

static void animFillRect(LedFB_GFX* g, int x, int y, int w, int h, uint16_t c,
                         int x0, int y0, int x1, int y1){
    for (int j = 0; j < h; ++j)
        animHLine(g, x, y + j, w, c, x0, y0, x1, y1);
}

static void animFillCircle(LedFB_GFX* g, int cx, int cy, int r, uint16_t c,
                           int x0, int y0, int x1, int y1){
    for (int dy = -r; dy <= r; ++dy){
        int dx = (int)sqrtf((float)(r * r - dy * dy));
        animHLine(g, cx - dx, cy + dy, 2 * dx + 1, c, x0, y0, x1, y1);
    }
}

// Puffy cloud shape adapted from Weather clock.
static void animCloudSmall(LedFB_GFX* g, int cx, int cy, uint16_t c,
                           int x0, int y0, int x1, int y1){
    animFillCircle(g, cx - 4, cy + 1, 2, c, x0, y0, x1, y1);
    animFillCircle(g, cx, cy - 1, 3, c, x0, y0, x1, y1);
    animFillCircle(g, cx + 4, cy + 1, 2, c, x0, y0, x1, y1);
    animFillRect(g, cx - 4, cy + 1, 9, 2, c, x0, y0, x1, y1);
}

// Twinkling star field (same fading idea as Weather clock).
static void drawAnimStars(LedFB_GFX* g, int x0, int y0, float t, int brightness,
                          int clipX0, int clipX1){
    static const int8_t STARS[9][2] = {
        {4, 2}, {11, 5}, {18, 1}, {25, 6}, {38, 3}, {50, 7}, {60, 2}, {7, 10}, {44, 10}
    };
    if (brightness <= 0) return;
    for (int i = 0; i < 9; ++i){
        float s = sinf(t * (0.8f + i * 0.17f) + i * 1.4f);
        if (s < -0.25f) continue;
        int b = (int)(((s > 0.55f) ? 255 : 115) * brightness / 255);
        if (b < 18) continue;
        uint16_t c = animScale(COL_SOFT, b);
        int x = x0 + STARS[i][0], y = y0 + STARS[i][1];
        animPx(g, x, y, c, clipX0, ANIM_Y0, clipX1, ANIM_Y1);
        if (s > 0.9f && b > 90){
            uint16_t d = animScale(COL_SOFT, b * 2 / 5);
            animPx(g, x - 1, y, d, clipX0, ANIM_Y0, clipX1, ANIM_Y1);
            animPx(g, x + 1, y, d, clipX0, ANIM_Y0, clipX1, ANIM_Y1);
            animPx(g, x, y - 1, d, clipX0, ANIM_Y0, clipX1, ANIM_Y1);
            animPx(g, x, y + 1, d, clipX0, ANIM_Y0, clipX1, ANIM_Y1);
        }
    }
}

// Sunrise / sunset landscape in the top-right panel (x=60..127, y=2..34).
static void drawAnimSunScene(LedFB_GFX* g, bool sunset, uint32_t nowms){
    const int x0 = ANIM_X0, x1 = ANIM_X1, y0 = ANIM_Y0, y1 = ANIM_Y1;
    const int horizon = 28;
    const int w = x1 - x0 + 1;
    const float t = nowms / 1000.0f;
    const float cyc = fmodf(nowms / 16000.0f, 1.0f);
    const float up = sunset ? (1.0f - cyc) : cyc; // 0 = below/dark, 1 = high/bright

    gfxh::fillRect(g, x0, y0, w, y1 - y0 + 1, 0);

    // horizon glow (purple -> red -> orange -> yellow as sun goes up)
    uint16_t glow;
    if (up < 0.5f) glow = animLerp(COL_ANIM_PURPLE, COL_RED, up * 2.0f);
    else           glow = animLerp(COL_RED, COL_ORANGE, (up - 0.5f) * 2.0f);
    uint16_t topGlow = (up > 0.82f) ? animLerp(COL_ORANGE, COL_YELLOW, (up - 0.82f) / 0.18f) : glow;
    for (int k = 0; k < 7; ++k){
        float f = up * (1.0f - (float)k / 7.5f);
        if (f <= 0.02f) continue;
        uint16_t c = animLerp(0, (k == 0) ? topGlow : glow, f);
        gfxh::hline(g, x0, horizon - k, w, c);
    }

    // stars fade out as the sun rises / fade in as it sets
    drawAnimStars(g, x0, y0, t, (int)(255.0f * (1.0f - up)), x0, x1);

    // drifting clouds (from Weather clock cloud shape)
    uint16_t cc = animLerp(COL_ANIM_CLOUD_DARK, COL_ANIM_CLOUD_BLUE, 0.35f + 0.65f * up);
    int c1 = x0 - 14 + (int)fmodf(nowms / 190.0f, (float)(w + 34));
    animCloudSmall(g, c1, y0 + 10, cc, x0, y0, x1, horizon - 1);
    int c2 = x1 + 15 - (int)fmodf(nowms / 260.0f, (float)(w + 34));
    animCloudSmall(g, c2, y0 + 16, animScale(cc, 180), x0, y0, x1, horizon - 1);

    // sun disc and rotating rays
    int cx = x0 + w / 2;
    int cy = (int)lroundf(35.0f - up * 23.0f); // 35 (hidden) .. 12 (high)
    int r = 6 + ((sinf(t * 1.6f) > 0.6f) ? 1 : 0);
    uint16_t sc = (up < 0.5f) ? animLerp(COL_RED, COL_ORANGE, up * 2.0f)
                              : animLerp(COL_ORANGE, COL_YELLOW, (up - 0.5f) * 2.0f);
    animFillCircle(g, cx, cy, r, sc, x0, y0, x1, horizon - 1);
    const float spin = t * 0.5f;
    for (int i = 0; i < 8; ++i){
        float a = spin + i * (CAL_PI / 4.0f);
        int len = r + ((i % 2) ? 4 : 5);
        for (int d = r + 2; d <= len; ++d){
            int rx = cx + (int)lroundf(cosf(a) * d);
            int ry = cy + (int)lroundf(sinf(a) * d);
            animPx(g, rx, ry, sc, x0, y0, x1, horizon - 1);
        }
    }

    // water / ground rows
    gfxh::fillRect(g, x0, horizon, w, y1 - horizon + 1, COL_ANIM_WATER);
    gfxh::hline(g, x0, horizon, w, animLerp(COL_ANIM_CLOUD_BLUE, glow, 0.5f + 0.5f * up));
    uint16_t rc = animLerp(COL_ANIM_WATER, sc, 0.35f + 0.65f * up);
    for (int row = 0; row < 3; ++row){
        int yy = horizon + 1 + row * 2;
        if (yy > y1) break;
        int shimmer = (int)lroundf(sinf(t * 2.7f + row * 1.6f) * 3.0f);
        int half = 8 - row * 2;
        for (int x = cx - half + shimmer; x < cx + half + shimmer; x += 2)
            animPx(g, x, yy, rc, x0, y0, x1, y1);
    }
}

// Moon with drifting clouds and twinkling stars in the top-right panel.
static void drawAnimMoonScene(LedFB_GFX* g, float phase, float illumF, uint32_t nowms){
    float t = nowms / 1000.0f;
    drawAnimStars(g, ANIM_X0, ANIM_Y0, t, 255, 60, 86);
    drawMoonShape(g, 74, 17, 12, phase >= 0.5f, 2.0f * illumF - 1.0f, nowms);
    int span = 40;
    int c1 = 52 + (int)fmodf(nowms / 135.0f, (float)span);
    animCloudSmall(g, c1, 30, COL_ANIM_CLOUD_DARK, 60, 21, 86, 34);
    int c2 = 92 - (int)fmodf(nowms / 190.0f, (float)span);
    animCloudSmall(g, c2, 26, COL_ANIM_CLOUD_BLUE, 60, 21, 86, 34);
}

static void drawLunarScreen(LedFB_GFX* g, const struct tm& t, time_t now_t,
                            uint32_t nowms, bool use24h, bool blink,
                            float lat, float lon, uint8_t sceneSel,
                            uint8_t font, Arduino_Canvas_Mono* mask){
    AstroData a = computeAstro(now_t, t, lat, lon);

    // ---- top-left: big clock + date with year ----
    int hh = t.tm_hour;
    if (!use24h){
        hh %= 12;
        if (hh == 0) hh = 12;
    }
    const uint8_t dig[4] = {
        (uint8_t)(hh / 10), (uint8_t)(hh % 10),
        (uint8_t)(t.tm_min / 10), (uint8_t)(t.tm_min % 10)
    };
    static const int16_t bx[4] = {5, 17, 33, 45};
    for (int i = 0; i < 4; ++i) drawClockDigit(g, dig[i], bx[i], 4, COL_WHITE);
    if (!blink || ((nowms / 1000U) & 1U) == 0){
        gfxh::fillRect(g, 29, 8, 3, 3, COL_WHITE);
        gfxh::fillRect(g, 29, 15, 3, 3, COL_WHITE);
    }

    const char* wds = kWdShortRu[(t.tm_wday + 7) % 7];
    bool bi = (font != FONT_PIXEL && mask);
    char fullB[32];
    snprintf(fullB, sizeof(fullB), "%s %02d.%02d.%02d", wds,
             t.tm_mday, t.tm_mon + 1, (t.tm_year + 1900) % 100);
    if (!bi || !drawBuiltinCentered(g, mask, font, fullB, 0, 59, 23, COL_WHITE)){
        char pre[8], rest[28];
        snprintf(pre, sizeof(pre), "%s,", wds);
        snprintf(rest, sizeof(rest), "%d %s %d", t.tm_mday,
                 kMonthShortRu[(t.tm_mon + 12) % 12], t.tm_year + 1900);
        int pw = textWidth(pre), fw = pw + 2 + textWidth(rest);
        int dx = (59 - fw) / 2;
        drawText(g, dx, 26, pre, COL_BLUE);
        drawText(g, dx + pw + 2, 26, rest, COL_WHITE);
    }

    // ---- animated top-right scene ----
    int scene = sceneSel;
    if (scene == 3){ // auto: sunrise/sunset near their times, otherwise moon
        scene = 0;
        if (a.hasSun){
            int nowMin = t.tm_hour * 60 + t.tm_min;
            int d1 = abs(nowMin - a.sunrise); if (d1 > 720) d1 = 1440 - d1;
            int d2 = abs(nowMin - a.sunset);  if (d2 > 720) d2 = 1440 - d2;
            if (d1 <= 45) scene = 1;
            else if (d2 <= 45) scene = 2;
        }
    }
    if (scene != 0){
        drawAnimSunScene(g, scene == 2, nowms);
    } else {
        float illumF = (1.0f - cosf(2.0f * CAL_PI * a.phase)) * 0.5f;
        drawAnimMoonScene(g, a.phase, illumF, nowms);

        // ---- phase name + illumination ----
        static const char* const kPhase[8] = {
            "Новолуние", "Молодая", "1 четв.", "Растущая",
            "Полнолуние", "Убывающая", "3 четв.", "Старая"
        };
        int pidx = ((int)floorf(a.phase * 8.0f + 0.5f)) & 7;
        const char* pn = kPhase[pidx];
        if (!drawBuiltinCentered(g, mask, font, pn, 84, 44, 1, COL_WHITE))
            drawText(g, 88 + (40 - textWidth(pn)) / 2, 4, pn, COL_WHITE);
        char pct[24];
        snprintf(pct, sizeof(pct), "Луна %d%%", a.illum);
        if (!drawBuiltinCentered(g, mask, font, pct, 84, 44, 10, COL_MOON_LIGHT))
            drawText(g, 88 + (40 - textWidth(pct)) / 2, 11, pct, COL_MOON_LIGHT);

        // ---- 5 mini phase icons, current illumination highlighted ----
        static const uint8_t kMiniPct[5] = {15, 35, 60, 85, 100};
        int best = (a.illum * 4 + 50) / 100;
        for (int i = 0; i < 5; ++i){
            int cx = 91 + i * 8, cy = 25;
            if (i == best) roundRectOutline(g, cx - 4, cy - 4, 9, 9, 2, COL_BLUE);
            drawMoonShape(g, cx, cy, 3, true, kMiniPct[i] * 0.02f - 1.0f);
        }
    }

    // ---- separators ----
    gfxh::vline(g, 59, 2, 33, COL_SOFT);
    gfxh::hline(g, 3, 35, 122, COL_SOFT);
    gfxh::hline(g, 3, 59, 122, COL_SOFT);
    gfxh::vline(g, 38, 36, 23, COL_SOFT);
    gfxh::vline(g, 90, 36, 23, COL_SOFT);

    // ---- bottom left: sunrise ----
    drawBigSun(g, 4, 50, COL_YELLOW);
    gfxh::hline(g, -1, 53, 11, COL_YELLOW);
    if (!drawBuiltinCentered(g, mask, font, "Восход", 0, 38, 36, COL_WHITE)){
        int tw = textWidth("Восход");
        drawText(g, (38 - tw) / 2, 38, "Восход", COL_WHITE);
    }
    if (a.hasSun) drawLunarTime(g, mask, font, 12, 26, 14, a.sunrise, COL_WHITE);

    // ---- bottom middle: day length + sun + bar ----
    drawBigSun(g, 44, 46, COL_YELLOW);
    const char* lbl = bi ? "Длина" : "Длина дня";
    if (!drawBuiltinCentered(g, mask, font, lbl, 39, 51, 36, COL_WHITE)){
        int lblw = textWidth(lbl);
        drawText(g, 39 + (51 - lblw) / 2, 38, lbl, COL_WHITE);
    }
    char dl[16];
    snprintf(dl, sizeof(dl), "%dч %02dм", a.dayLen / 60, a.dayLen % 60);
    // Digits are shifted +2 px to the right so they do not touch the sun at cx=44.
    if (!drawBuiltinCentered(g, mask, font, dl, 41, 51, 44, COL_YELLOW))
        drawTextTall(g, 41 + (51 - textWidth(dl)) / 2, 44, dl, COL_YELLOW);
    // 24h day/night bar (x=41..88, 48 px), ticks at sunrise/sunset
    const int barX = 41, barW = 48, barY = 54;
    for (int i = 0; i < barW; ++i){
        int m = (i * 1440) / barW;
        bool day;
        if (!a.hasSun) day = a.polarDay;
        else if (a.sunrise <= a.sunset) day = (m >= a.sunrise && m < a.sunset);
        else day = (m >= a.sunrise || m < a.sunset);
        gfxh::fillRect(g, barX + i, barY, 1, 3, day ? COL_YELLOW : COL_BLUE);
    }
    if (a.hasSun){
        int sx = barX + a.sunrise * (barW - 1) / 1440;
        int ex = barX + a.sunset * (barW - 1) / 1440;
        if (sx < barX) sx = barX; if (sx >= barX + barW) sx = barX + barW - 1;
        if (ex < barX) ex = barX; if (ex >= barX + barW) ex = barX + barW - 1;
        gfxh::vline(g, sx, barY, 3, COL_WHITE);
        gfxh::vline(g, ex, barY, 3, COL_WHITE);
    }

    // ---- bottom right: sunset ----
    drawBigSun(g, 97, 50, COL_ORANGE);
    gfxh::hline(g, 92, 53, 11, COL_ORANGE);
    if (!drawBuiltinCentered(g, mask, font, "Закат", 91, 37, 36, COL_WHITE)){
        int tw = textWidth("Закат");
        drawText(g, 91 + (37 - tw) / 2, 38, "Закат", COL_WHITE);
    }
    if (a.hasSun) drawLunarTime(g, mask, font, 104, 25, 105, a.sunset, COL_WHITE);
}

} // namespace

CalendarModule::CalendarModule() : GenericModule(T_calendar, true) {
    _cb.id = (uint32_t)(uintptr_t)this;
    _cb.callback = [this](LedFB_GFX* gfx){ _draw(gfx); };
    _cb.layer = -1;
    _cb.solo = true;   // full-screen calendar hides all other layers and the effect
    set(1000, TASK_FOREVER, [this](){ _poll(); });
    ts.addTask(*this);
}

CalendarModule::~CalendarModule(){
    stop();
    ts.deleteTask(*this);
}

void CalendarModule::start(){
    if (!_attached){
        std::lock_guard<std::mutex> lock(_mtx);
        display.attachOverlay(_cb);
        _attached = true;
        LOGI(T_calendar, println, "calendar overlay attached");
    }
    enable();
    forceNextIteration();
}

void CalendarModule::stop(){
    disable();
    if (_attached){
        std::lock_guard<std::mutex> lock(_mtx);
        display.detachOverlay(_cb.id);
        _attached = false;
        LOGI(T_calendar, println, "calendar overlay detached");
    }
}

void CalendarModule::setMode(uint8_t mode){
    if (mode > 1) return;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        _mode = mode;
    }
    if (_attached) forceNextIteration();
}

void CalendarModule::load_cfg(JsonVariantConst cfg){
    {
        std::lock_guard<std::mutex> lock(_mtx);
        _use24h = cfg[T_cal_24h] | _use24h;
        _blink_colon = cfg[T_cal_blink] | _blink_colon;
        bool old_auto = _holiday_auto;
        _holiday_auto = cfg[T_cal_auto] | _holiday_auto;
        if (cfg[T_cal_text].is<const char*>())
            _holiday_manual = cfg[T_cal_text].as<const char*>();
        int dx = cfg[T_cal_dpx] | (int)_date_pos_x;
        if (dx < -64) dx = -64;
        if (dx > 64) dx = 64;
        _date_pos_x = (int16_t)dx;
        int dy = cfg[T_cal_dpy] | (int)_date_pos_y;
        if (dy < 0) dy = 0;
        if (dy > 56) dy = 56;
        _date_pos_y = (int16_t)dy;
        int tf = cfg[T_cal_font] | (int)_text_font;
        if (tf == 5) tf = 0;                 // Tiny Simon option -> built-in 5x8
        if (tf != FONT_PIXEL && tf != 0) tf = FONT_PIXEL;
        _text_font = (uint8_t)tf;
        int md = cfg[T_cal_mode] | (int)_mode;
        if (md < 0 || md > 1) md = 0;
        _mode = (uint8_t)md;
        int sc = cfg[T_cal_scene] | (int)_lunar_scene;
        if (sc < 0 || sc > 3) sc = 0;
        _lunar_scene = (uint8_t)sc;
        float la = cfg[T_cal_lat] | _lat;
        if (la < -90.0f) la = -90.0f;
        if (la > 90.0f) la = 90.0f;
        _lat = la;
        float lo = cfg[T_cal_lon] | _lon;
        if (lo < -180.0f) lo = -180.0f;
        if (lo > 180.0f) lo = 180.0f;
        _lon = lo;
        int ai = cfg[T_cal_aint] | (int)_auto_interval;
        if (ai < 1) ai = 1;
        if (ai > 10) ai = 10;
        _auto_interval = (uint8_t)ai;
        int ad = cfg[T_cal_adur] | (int)_auto_duration;
        if (ad < 0) ad = 0;
        if (ad > 60) ad = 60;
        _auto_duration = (uint8_t)ad;
        if (old_auto != _holiday_auto && !_holiday_auto){
            _fetched_holiday = "";
            _fetched_day = -1;
        }
    }
    if (_attached) forceNextIteration();
}

void CalendarModule::generate_cfg(JsonVariant cfg) const{
    cfg[T_cal_24h] = _use24h;
    cfg[T_cal_blink] = _blink_colon;
    cfg[T_cal_auto] = _holiday_auto;
    cfg[T_cal_text] = _holiday_manual;
    cfg[T_cal_dpx] = _date_pos_x;
    cfg[T_cal_dpy] = _date_pos_y;
    cfg[T_cal_font] = (int)_text_font;
    cfg[T_cal_mode] = _mode;
    cfg[T_cal_scene] = _lunar_scene;
    cfg[T_cal_lat] = _lat;
    cfg[T_cal_lon] = _lon;
    cfg[T_cal_aint] = _auto_interval;
    cfg[T_cal_adur] = _auto_duration;
}

String CalendarModule::_fetch_holiday(const struct tm& t){
    String out;
    char prefix[64];
    snprintf(prefix, sizeof(prefix), "%d %s %d - ",
             t.tm_mday, datefmt::ru_mon_full[(t.tm_mon + 12) % 12], t.tm_year + 1900);

    HTTPClient http;
    http.setTimeout(6000);
    if (!http.begin("http://www.calend.ru/rss/today-holidays.rss")){
        LOGW(T_calendar, println, "calend.ru RSS begin failed");
        return out;
    }
    int code = http.GET();
    if (code != HTTP_CODE_OK){
        LOGW(T_calendar, printf, "calend.ru RSS HTTP %d\n", code);
        http.end();
        return out;
    }
    String payload = http.getString();
    http.end();

    int pos = 0;
    while ((pos = payload.indexOf("<item>", pos)) >= 0){
        int ts = payload.indexOf("<title>", pos);
        int te = payload.indexOf("</title>", ts + 7);
        if (ts < 0 || te < 0) break;
        String title = payload.substring(ts + 7, te);
        if (title.startsWith(prefix)){
            out = title.substring(strlen(prefix));
            out.replace("&amp;", "&");
            out.replace("&quot;", "\"");
            out.replace("&#039;", "'");
            out.replace("&nbsp;", " ");
            out.trim();
            if (out.length()) break;
        }
        int pe = payload.indexOf("</item>", te);
        if (pe < 0) break;
        pos = pe + 7;
    }
    return out;
}

bool CalendarModule::_fetch_weather(){
    WeatherConfig wc;
    if (!weatherLoadConfig(wc) || !wc.hasOwm())
        return false;

    String url;
    url.reserve(160);
    url += "http://api.openweathermap.org/data/2.5/weather?units=metric&lang=ru&id=";
    url += wc.cityId;
    url += "&APPID=";
    url += wc.apikey;

    HTTPClient http;
    http.setTimeout(6000);
    if (!http.begin(url)){
        LOGW(T_calendar, println, "OpenWeather begin failed");
        return false;
    }
    int code = http.GET();
    if (code != HTTP_CODE_OK){
        LOGW(T_calendar, printf, "OpenWeather HTTP %d\n", code);
        http.end();
        return false;
    }

    JsonDocument filter;
    filter["main"]["temp"] = true;
    filter["main"]["temp_min"] = true;
    filter["main"]["temp_max"] = true;
    filter["weather"][0]["id"] = true;
    filter["weather"][0]["icon"] = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, *http.getStreamPtr(), DeserializationOption::Filter(filter));
    http.end();
    if (err){
        LOGW(T_calendar, printf, "OpenWeather JSON error: %s\n", err.c_str());
        return false;
    }

    float temp = doc["main"]["temp"] | 0.0f;
    float tmin = doc["main"]["temp_min"] | temp;
    float tmax = doc["main"]["temp_max"] | temp;
    int wid = doc["weather"][0]["id"] | 800;
    const char* icon = doc["weather"][0]["icon"] | "01d";
    bool night = icon && icon[0] && icon[strlen(icon) - 1] == 'n';

    std::lock_guard<std::mutex> lock(_mtx);
    _w_temp = temp;
    _w_tmin = tmin;
    _w_tmax = tmax;
    _w_id = wid;
    _w_night = night;
    _w_valid = true;
    return true;
}

void CalendarModule::_poll(){
    if (!WiFi.isConnected()){
        setInterval(30000UL);
        return;
    }
    time_t now = time(nullptr);
    if (now < 1700000000){
        setInterval(30000UL);
        return;
    }
    struct tm t;
    localtime_r(&now, &t);
    const int daykey = (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;

    bool busy = _fetch_busy;
    bool need_hol = false, need_w = false;
    if (!busy){
        std::lock_guard<std::mutex> lock(_mtx);
        need_hol = _holiday_auto && _fetched_day != daykey;
        need_w = _w_last == 0 || (uint32_t)now - _w_last >= 900u;
    }
    if (!busy && (need_hol || need_w)){
        _fetch_busy = true;
        // Network I/O must not run in the main loop/TaskScheduler task.
        if (xTaskCreatePinnedToCore(_fetchTaskEntry, "calfetch", 8192, this, 1, nullptr, 0) != pdPASS){
            _fetch_busy = false;
        }
    }

    setInterval(300000UL); // wake every 5 min; actual weather refresh ~15 min
}

void CalendarModule::_fetchTaskEntry(void* arg){
    static_cast<CalendarModule*>(arg)->_fetchTask();
}

void CalendarModule::_fetchTask(){
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    const int daykey = (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;

    bool need_hol = false;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        need_hol = _holiday_auto && _fetched_day != daykey;
    }
    if (need_hol){
        String fetched = _fetch_holiday(t);
        std::lock_guard<std::mutex> lock(_mtx);
        _fetched_holiday = fetched;
        _fetched_day = daykey;   // remember the attempt (even empty/failed) until tomorrow
    }

    bool need_w = false;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        need_w = _w_last == 0 || (uint32_t)now - _w_last >= 900u;
    }
    if (need_w){
        _fetch_weather(); // on failure keeps the last good snapshot, if any
        std::lock_guard<std::mutex> lock(_mtx);
        _w_last = (uint32_t)now; // back off even on failure to avoid retry storm
    }

    _fetch_busy = false;
    vTaskDelete(nullptr);
}

void CalendarModule::_draw(LedFB_GFX* gfx){
    if (!gfx) return;
    std::lock_guard<std::mutex> lock(_mtx);

    time_t now_t = time(nullptr);
    struct tm t;
    localtime_r(&now_t, &t);
    const uint32_t nowms = millis();
    const char* lng = embui.getLang();
    const bool ru = (lng && strcmp(lng, "ru") == 0);
    const int year = t.tm_year + 1900;
    const int month = t.tm_mon + 1;
    const bool have_local = (now_t >= 1700000000);

    gfx->fillScreen(0);
    if (_text_font != FONT_PIXEL) ensureTextMask(_txt_mask);
    if (_mode == 1){
        drawLunarScreen(gfx, t, now_t, nowms, _use24h, _blink_colon, _lat, _lon,
                        _lunar_scene, _text_font, _txt_mask.get());
        return;
    }

    // ---- left: big clock (5x7 glyphs, 17 px tall) ----
    int hh = t.tm_hour;
    if (!_use24h){
        hh %= 12;
        if (hh == 0) hh = 12;
    }
    const uint8_t dig[4] = {
        (uint8_t)(hh / 10), (uint8_t)(hh % 10),
        (uint8_t)(t.tm_min / 10), (uint8_t)(t.tm_min % 10)
    };
    static const int16_t bx[4] = {4, 15, 29, 40};
    for (int i = 0; i < 4; ++i)
        drawClockDigit(gfx, dig[i], bx[i], 5, COL_WHITE);
    if (!_blink_colon || ((nowms / 500U) & 1U) == 0){
        gfxh::fillRect(gfx, 26, 8, 3, 3, COL_WHITE);
        gfxh::fillRect(gfx, 26, 16, 3, 3, COL_WHITE);
    }

    // ---- left: date line ("Вт, 16 дек") ----
    char datebuf[48];
    if (ru)
        snprintf(datebuf, sizeof(datebuf), "%s, %d %s",
                 kWdShortRu[(t.tm_wday + 7) % 7], t.tm_mday,
                 kMonthShortRu[(t.tm_mon + 12) % 12]);
    else
        snprintf(datebuf, sizeof(datebuf), "%s %d %s",
                 kWdShortEn[(t.tm_wday + 7) % 7], t.tm_mday,
                 kMonthShortEn[(t.tm_mon + 12) % 12]);
    if (!drawBuiltinCentered(gfx, _txt_mask.get(), _text_font, datebuf,
                             _date_pos_x, LEFT_W, _date_pos_y - 2, COL_SOFT)){
        int dtw = textWidth(datebuf);
        int dtx = (LEFT_W - dtw) / 2 + _date_pos_x;
        drawText(gfx, dtx, _date_pos_y, datebuf, COL_SOFT);
    }

    // ---- left: solid separators + weather ----
    gfxh::hline(gfx, 2, 32, 49, COL_SOFT);
    drawWeather(gfx, _w_valid, _w_id, _w_night, _w_temp, _w_tmin, _w_tmax);
    gfxh::hline(gfx, 2, 50, 49, COL_SOFT);
    // rows 51..63 on the left stay free for the MQTT sensors overlay.

    // ---- solid vertical divider ----
    gfxh::vline(gfx, DIV_X, 0, 64, COL_SOFT);

    // ---- right: month title + chevrons ----
    char title[32];
    snprintf(title, sizeof(title), "%s %d",
             ru ? kMonRu[t.tm_mon] : kMonEn[t.tm_mon], year);
    int ttw = 0, ttx = 0;
    bool tdrew = false;
    if (_text_font != FONT_PIXEL && _txt_mask){
        int ix, iw;
        if (renderBuiltinText(_txt_mask.get(), _text_font, title, ix, iw)){
            ttw = iw;
            ttx = RIGHT_X + (RIGHT_W - iw) / 2;
            blitMonoRegion(gfx, _txt_mask->getFramebuffer(), ix, 0, iw, TXT_MASK_H,
                           ttx, 1, COL_WHITE, RIGHT_X, 127);
            tdrew = true;
        }
    }
    if (!tdrew){
        ttw = textWidth(title);
        ttx = RIGHT_X + (RIGHT_W - ttw) / 2;
        drawText(gfx, ttx, 3, title, COL_WHITE);
    }
    if (ttx >= 62 && ttx + ttw <= 121){
        drawText(gfx, 58, 3, "<", COL_SOFT);
        drawText(gfx, 122, 3, ">", COL_SOFT);
    }

    // ---- right: weekday headers ----
    const char* const* wd = ru ? kWdHeadRu : kWdHeadEn;
    for (int c = 0; c < 7; ++c){
        const int x0 = CAL_X + c * CAL_PITCH;
        const uint16_t col = (c >= 5) ? COL_RED : COL_SOFT;
        if (!drawBuiltinCentered(gfx, _txt_mask.get(), _text_font, wd[c],
                                 x0, CAL_PITCH, 10, col, x0, x0 + CAL_PITCH - 1))
            drawText(gfx, x0, 12, wd[c], col);
    }
    gfxh::hline(gfx, CAL_X, 20, 69, COL_SOFT);

    // ---- right: month grid (3x5 digits, 10 px columns) ----
    const int first = weekdayMon(year, month, 1);
    const int ndays = daysInMonth(year, month);
    const int weeks = (first + ndays + 6) / 7;
    const int pitch = (weeks <= 5) ? 7 : 6;
    for (int week = 0; week < weeks; ++week){
        const int cy = DAY_Y + week * pitch;
        for (int col = 0; col < 7; ++col){
            int day = week * 7 + col - first + 1;
            if (day < 1 || day > ndays) continue;
            const int x0 = CAL_X + col * CAL_PITCH;
            const bool red = isRedDay(year, month, day);
            const bool today = have_local && (day == t.tm_mday);
            if (today){
                if (day >= 10)
                    roundRectOutline(gfx, x0 - 2, cy - 1, 11, 7, 2, COL_BLUE);
                else
                    roundRectOutline(gfx, x0 + 1, cy - 1, 7, 7, 2, COL_BLUE);
            }
            char dbuf[4];
            if (day >= 10){
                dbuf[0] = (char)('0' + day / 10);
                dbuf[1] = (char)('0' + day % 10);
                dbuf[2] = 0;
                drawText(gfx, x0, cy, dbuf, red ? COL_RED : COL_WHITE);
            } else {
                dbuf[0] = (char)('0' + day);
                dbuf[1] = 0;
                drawText(gfx, x0 + 3, cy, dbuf, red ? COL_RED : COL_WHITE);
            }
        }
    }

    // ---- right bottom: today's holiday / day ticker (only when known) ----
    String hol;
    if (_holiday_auto && _fetched_day == (year * 10000 + month * 100 + t.tm_mday) &&
        _fetched_holiday.length()){
        hol = _fetched_holiday;
    } else if (_holiday_manual.length()){
        hol = _holiday_manual;
    }
    if (hol.length()){
        const char* txt = hol.c_str();
        bool drew = false;
        if (_text_font != FONT_PIXEL && _txt_mask &&
            utf8Len(txt) * 8 + 16 <= TXT_MASK_W){
            int ix, iw;
            if (renderBuiltinText(_txt_mask.get(), _text_font, txt, ix, iw)){
                const uint8_t* fb = _txt_mask->getFramebuffer();
                if (iw <= TICK_W){
                    int hx = TICK_X + (TICK_W - iw) / 2;
                    blitMonoRegion(gfx, fb, ix, 0, iw, TXT_MASK_H, hx, 56, COL_SOFT,
                                   TICK_X, TICK_X + TICK_W - 1);
                } else {
                    int total = TICK_W + iw + 12;
                    int off = (int)((nowms * 20UL / 1000UL) % (uint32_t)total);
                    blitMonoRegion(gfx, fb, ix - TICK_W + off, 0, TICK_W, TXT_MASK_H,
                                   TICK_X, 56, COL_SOFT, TICK_X, TICK_X + TICK_W - 1);
                }
                drew = true;
            }
        }
        if (!drew){
            int hw = textWidth(txt);
            if (hw <= TICK_W){
                int hx = TICK_X + (TICK_W - hw) / 2;
                drawText(gfx, hx, 58, txt, COL_SOFT, TICK_X, TICK_X + TICK_W - 1);
            } else {
                int total = TICK_W + hw + 12;
                int off = (int)((nowms * 20UL / 1000UL) % (uint32_t)total);
                int hx = TICK_X + TICK_W - off;
                drawText(gfx, hx, 58, txt, COL_SOFT, TICK_X, TICK_X + TICK_W - 1);
            }
        }
    }
}
