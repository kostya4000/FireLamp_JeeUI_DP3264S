#include "mod_flipclock.hpp"
#include <time.h>
#include <string.h>
#include <string>
#include <math.h>
#include <ArduinoJson.h>
#include "log.h"
#include "gfx_helpers.hpp"
#include "fonts.h"
#include "date_format.hpp"
#include "EmbUI.h"

static constexpr const char* T_flip_seconds = "show_seconds";
static constexpr const char* T_flip_24h     = "use24h";
static constexpr const char* T_flip_blink   = "blink_colon";
static constexpr const char* T_flip_pos_x   = "pos_x";
static constexpr const char* T_flip_pos_y   = "pos_y";
static constexpr const char* T_flip_col_txt = "color_txt";
static constexpr const char* T_flip_col_card= "color_card";
static constexpr const char* T_flip_col_bg  = "color_bg";
static constexpr const char* T_flip_date_on = "date_on";
static constexpr const char* T_flip_date_style = "date_style";
static constexpr const char* T_flip_date_fmt = "date_fmt";
static constexpr const char* T_flip_date_font = "date_font";
static constexpr const char* T_flip_date_color = "date_color";
static constexpr const char* T_flip_date_x = "date_x";
static constexpr const char* T_flip_date_y = "date_y";
static constexpr const char* T_flip_date_xoff = "date_xoff";
static constexpr const char* T_flip_date_yoff = "date_yoff";
static constexpr const char* T_flip_date_mon = "date_mon";
static constexpr const char* T_flip_date_w = "date_w";
static constexpr const char* T_flip_date_h = "date_h";
static constexpr const char* T_flip_date_alpha = "date_alpha";
static constexpr uint32_t FLIP_ANIM_MS = 360;

// 5x7 digit glyphs (same shapes as Adafruit glcdfont, only 10 digits to keep
// the firmware-embedded table tiny). Each column byte: bit0 = top row.
static const uint8_t kFlipDigits[10][5] = {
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

namespace {

struct FlipLayout {
    int n;
    int cw, ch, sc;
    int y, split;
    int cardX[6];
    int digitX[6];
    int digitY;
    int colonX[2];
    int dot;
};

static void fillRoundRect(LedFB_GFX* g, int x, int y, int w, int h, int r, uint16_t c){
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int row = 0; row < h; ++row){
        int inset = 0;
        if (row < r) inset = r - row;
        else if (row >= h - r) inset = row - (h - r) + 1;
        gfxh::fillRect(g, x + inset, y + row, w - inset * 2, 1, c);
    }
}

static inline void blockRect(LedFB_GFX* g, int x, int y, int w, int h,
                             uint16_t c, int clip0, int clip1){
    int y0 = y, y1 = y + h;
    if (y1 <= clip0 || y0 >= clip1) return;
    if (y0 < clip0) y0 = clip0;
    if (y1 > clip1) y1 = clip1;
    if (y1 > y0) gfxh::fillRect(g, x, y0, w, y1 - y0, c);
}

static void drawDigitPart(LedFB_GFX* g, uint8_t d, int x, int y, int sc,
                          uint16_t c, int clip0, int clip1){
    const uint8_t* gl = kFlipDigits[d % 10];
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
static void drawTopSqueeze(LedFB_GFX* g, uint8_t d, int x, int y, int sc,
                           uint16_t c, int topH, int split, float k){
    const uint8_t* gl = kFlipDigits[d % 10];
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
static void drawFlapFall(LedFB_GFX* g, uint8_t d, int x, int y, int sc,
                         uint16_t c, int topH, int bottomH, int split, float f){
    if (f <= 0.0f || topH <= 0 || bottomH <= 0) return;
    const float k = (float)bottomH / (float)topH;
    const uint8_t* gl = kFlipDigits[d % 10];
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

static void drawFlippingDigit(LedFB_GFX* g, uint8_t od, uint8_t nd,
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

static FlipLayout makeLayout(int W, int H, bool seconds, bool date_on){
    FlipLayout L{};
    const bool small = (W < 100 || H < 48);
    L.n = seconds ? 6 : 4;
    int gapPair, colGap;
    if (seconds){
        if (!small){ L.sc = 3; L.cw = 17; L.ch = 32; gapPair = 2; colGap = 8; L.dot = 3; }
        else       { L.sc = 1; L.cw = 7;  L.ch = 12; gapPair = 1; colGap = 9; L.dot = 2; }
        int groupW = 2 * L.cw + gapPair;
        while (3 * groupW + 2 * colGap > W && colGap > 2) --colGap;
        int total = 3 * groupW + 2 * colGap;
        int margin = (W - total) / 2;
        if (margin < 0) margin = 0;
        for (int g = 0; g < 3; ++g){
            int gx = margin + g * (groupW + colGap);
            L.cardX[g * 2] = gx;
            L.cardX[g * 2 + 1] = gx + L.cw + gapPair;
        }
        L.colonX[0] = margin + groupW + colGap / 2;
        L.colonX[1] = margin + 2 * groupW + colGap + colGap / 2;
    } else {
        if (!small){
            L.sc = 4; L.cw = 26;
            L.ch = date_on ? 36 : 44;
            gapPair = 3; L.dot = 4;
        } else {
            L.sc = 2; L.cw = 13;
            L.ch = date_on ? 20 : 22;
            gapPair = 2; L.dot = 2;
        }
        int groupW = 2 * L.cw + gapPair;
        int margin = (W >= 120) ? 2 : 1;
        int colArea = W - 2 * groupW - 2 * margin;
        if (colArea < 6){ margin = 0; colArea = W - 2 * groupW; }
        if (colArea < 0) colArea = 0;
        L.cardX[0] = margin;
        L.cardX[1] = margin + L.cw + gapPair;
        int gx2 = margin + groupW + colArea;
        L.cardX[2] = gx2;
        L.cardX[3] = gx2 + L.cw + gapPair;
        L.colonX[0] = margin + groupW + colArea / 2;
    }
    // Reserve ~12 px at the bottom for the date row when it is enabled.
    int avail = H - (date_on ? 12 : 0);
    if (avail < L.ch) avail = H;
    L.y = (avail - L.ch) / 2;
    if (L.y < 0) L.y = 0;
    L.split = L.y + L.ch / 2;
    L.digitY = L.y + (L.ch - 7 * L.sc) / 2;
    if (L.digitY < L.y) L.digitY = L.y;
    for (int i = 0; i < L.n; ++i)
        L.digitX[i] = L.cardX[i] + (L.cw - 5 * L.sc) / 2;
    return L;
}

} // namespace

FlipClockModule::FlipClockModule() : GenericModule(T_flipclock, true) {
    _cb.id = (uint32_t)(uintptr_t)this;
    _cb.callback = [this](LedFB_GFX* gfx){ _draw(gfx); };
}

FlipClockModule::~FlipClockModule(){
    stop();
}

void FlipClockModule::start(){
    if (_attached) return;
    std::lock_guard<std::mutex> lock(_mtx);
    _reset = true;
    display.attachOverlay(_cb);
    _attached = true;
    LOGI(T_flipclock, println, "flip clock overlay attached");
}

void FlipClockModule::stop(){
    if (!_attached) return;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        display.detachOverlay(_cb.id);
        _attached = false;
    }
    LOGI(T_flipclock, println, "flip clock overlay detached");
}

void FlipClockModule::load_cfg(JsonVariantConst cfg){
    std::lock_guard<std::mutex> lock(_mtx);
    _show_seconds = cfg[T_flip_seconds] | _show_seconds;
    _use24h       = cfg[T_flip_24h] | _use24h;
    _blink_colon  = cfg[T_flip_blink] | _blink_colon;
    int px = cfg[T_flip_pos_x] | (int)_pos_x;
    if (px < -128) px = -128;
    if (px > 128) px = 128;
    _pos_x = (int16_t)px;
    int py = cfg[T_flip_pos_y] | (int)_pos_y;
    if (py < -128) py = -128;
    if (py > 128) py = 128;
    _pos_y = (int16_t)py;
    _color_txt    = (uint16_t)(cfg[T_flip_col_txt]  | _color_txt);
    _color_card   = (uint16_t)(cfg[T_flip_col_card] | _color_card);
    _color_bg     = (uint16_t)(cfg[T_flip_col_bg]   | _color_bg);

    _date_on    = cfg[T_flip_date_on] | _date_on;
    int ds      = cfg[T_flip_date_style] | _date_style;
    if (ds < 0 || ds > 2) ds = 0;
    _date_style = (uint8_t)ds;
    if (cfg[T_flip_date_fmt].is<const char*>())
        strlcpy(_date_fmt, cfg[T_flip_date_fmt].as<const char*>(), sizeof(_date_fmt));
    _date_font  = (uint8_t)(cfg[T_flip_date_font] | _date_font);
    if (_date_font >= fonts.size()) _date_font = 0;
    _date_color = (uint16_t)(cfg[T_flip_date_color] | _date_color);
    _date_x     = (int16_t)(cfg[T_flip_date_x] | _date_x);
    _date_y     = (int16_t)(cfg[T_flip_date_y] | _date_y);
    _date_xoff  = (int16_t)(cfg[T_flip_date_xoff] | _date_xoff);
    _date_yoff  = (int16_t)(cfg[T_flip_date_yoff] | _date_yoff);
    _date_mon_full = (cfg[T_flip_date_mon] | (int)_date_mon_full) != 0;
    int dw = cfg[T_flip_date_w] | (int)_date_w;
    if (dw < 8) dw = 8;
    if (dw > 252) dw = 252;
    _date_w = (uint8_t)dw;
    int dh = cfg[T_flip_date_h] | (int)_date_h;
    if (dh < 4) dh = 4;
    if (dh > 64) dh = 64;
    _date_h = (uint8_t)dh;
    int da = cfg[T_flip_date_alpha] | (int)_date_alpha;
    if (da < 0) da = 0;
    if (da > 255) da = 255;
    _date_alpha = (uint8_t)da;

    _date_mask.reset();
    if (_date_on){
        _date_mask = std::make_unique<Arduino_Canvas_Mono>(_date_w, _date_h, nullptr);
        _date_mask->begin();
        _date_mask->setTextWrap(false);
        _date_mask->setUTF8Print(true);
    }
    _reset = true;
}

void FlipClockModule::generate_cfg(JsonVariant cfg) const{
    cfg[T_flip_seconds] = _show_seconds;
    cfg[T_flip_24h] = _use24h;
    cfg[T_flip_blink] = _blink_colon;
    cfg[T_flip_pos_x] = _pos_x;
    cfg[T_flip_pos_y] = _pos_y;
    cfg[T_flip_col_txt] = _color_txt;
    cfg[T_flip_col_card] = _color_card;
    cfg[T_flip_col_bg] = _color_bg;
    cfg[T_flip_date_on] = _date_on;
    cfg[T_flip_date_style] = _date_style;
    cfg[T_flip_date_fmt] = _date_fmt;
    cfg[T_flip_date_font] = _date_font;
    cfg[T_flip_date_color] = _date_color;
    cfg[T_flip_date_x] = _date_x;
    cfg[T_flip_date_y] = _date_y;
    cfg[T_flip_date_xoff] = _date_xoff;
    cfg[T_flip_date_yoff] = _date_yoff;
    cfg[T_flip_date_mon] = _date_mon_full ? 1 : 0;
    cfg[T_flip_date_w] = _date_w;
    cfg[T_flip_date_h] = _date_h;
    cfg[T_flip_date_alpha] = _date_alpha;
}

void FlipClockModule::_draw(LedFB_GFX* gfx){
    if (!gfx) return;
    std::unique_lock<std::mutex> lock(_mtx, std::defer_lock);
    if (!lock.try_lock()) return;

    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);

    int hh = t.tm_hour;
    if (!_use24h){
        hh %= 12;
        if (hh == 0) hh = 12;
    }

    uint8_t target[6] = {
        (uint8_t)(hh / 10), (uint8_t)(hh % 10),
        (uint8_t)(t.tm_min / 10), (uint8_t)(t.tm_min % 10),
        (uint8_t)(t.tm_sec / 10), (uint8_t)(t.tm_sec % 10)
    };
    const int n = _show_seconds ? 6 : 4;
    const uint32_t nowms = millis();

    if (_reset){
        memcpy(_cur, target, n);
        memcpy(_from, target, n);
        _anim = false;
        _reset = false;
    } else {
        bool changed = false;
        for (int i = 0; i < n; ++i)
            if (_cur[i] != target[i]){ changed = true; break; }
        if (changed){
            memcpy(_from, _cur, n);
            memcpy(_cur, target, n);
            _anim_start = nowms;
            _anim = true;
        } else if (_anim && nowms - _anim_start >= FLIP_ANIM_MS){
            _anim = false;
        }
    }

    float phase = 1.0f;
    if (_anim){
        uint32_t el = nowms - _anim_start;
        if (el >= FLIP_ANIM_MS) _anim = false;
        else phase = (float)el / (float)FLIP_ANIM_MS;
    }

    const int W = gfx->width();
    const int H = gfx->height();
    FlipLayout L = makeLayout(W, H, _show_seconds, _date_on);
    for (int i = 0; i < L.n; ++i){
        L.cardX[i] += _pos_x;
        L.digitX[i] += _pos_x;
    }
    L.colonX[0] += _pos_x;
    L.colonX[1] += _pos_x;
    L.y += _pos_y;
    L.split += _pos_y;
    L.digitY += _pos_y;

    // Keep the effect visible behind the cards: no full-screen fill, only the
    // clock cards, digits, colon and hinge lines are drawn on top of it.

    const int radius = (L.sc >= 3) ? 2 : 1;
    for (int i = 0; i < L.n; ++i){
        const int cx = L.cardX[i];
        fillRoundRect(gfx, cx, L.y, L.cw, L.ch, radius, _color_card);
        if (_anim && _from[i] != _cur[i])
            drawFlippingDigit(gfx, _from[i], _cur[i], L.digitX[i], L.digitY, L.sc,
                              _color_txt, L.y, L.ch, L.split, phase);
        else
            drawDigitPart(gfx, _cur[i], L.digitX[i], L.digitY, L.sc,
                          _color_txt, L.y, L.y + L.ch);
        // Hinge gap between upper and lower halves.
        gfxh::hline(gfx, cx, L.split, L.cw, _color_bg);
    }

    const int dots = _show_seconds ? 2 : 1;
    const int ds = L.dot;
    if (!_blink_colon || ((nowms / 500U) & 1U) == 0){
        for (int i = 0; i < dots; ++i){
            const int cx = L.colonX[i] - ds / 2;
            const int y1 = L.y + L.ch * 3 / 8;
            const int y2 = L.y + L.ch * 5 / 8;
            gfxh::fillRect(gfx, cx, y1 - ds / 2, ds, ds, _color_txt);
            gfxh::fillRect(gfx, cx, y2 - ds / 2, ds, ds, _color_txt);
        }
    }

    if (_date_on && _date_mask){
        const char* lng = embui.getLang();
        const bool ru = (lng && strcmp(lng, "ru") == 0);
        const char* base_fmt = (_date_style == 0) ? "%d %m %Y"
                             : (_date_style == 1) ? "%d %h %a"
                             : _date_fmt;
        std::string dfmt = datefmt::formatLocalized(base_fmt, t, ru, _date_mon_full);
        char buf[64];
        std::strftime(buf, sizeof(buf), dfmt.c_str(), &t);

        uint8_t fi = _date_font;
        bool cyr = false;
        for (const char* p = buf; *p; ++p)
            if ((uint8_t)*p >= 0x80){ cyr = true; break; }
        if (ru && cyr && !(fi == 0 || fi == 1 || fi == 2 || fi == 20)) fi = 0;
        if (fi >= fonts.size()) fi = 0;

        _date_mask->fillScreen(0);
        _date_mask->setFont(fonts[fi]);
        _date_mask->setCursor(_date_xoff, fontBaselineY(fi, _date_h, _date_yoff));
        _date_mask->print(buf);

        gfx->drawBitmap_bgfade(_date_x, _date_y, _date_mask->getFramebuffer(),
                               _date_w, _date_h, _date_color, _date_alpha);
    }
}
