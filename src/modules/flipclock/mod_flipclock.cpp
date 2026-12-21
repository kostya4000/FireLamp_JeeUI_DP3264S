#include "mod_flipclock.hpp"
#include <time.h>
#include <string.h>
#include <string>
#include <math.h>
#include <ArduinoJson.h>
#include "log.h"
#include "gfx_helpers.hpp"
#include "flipclock_draw.hpp"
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

namespace {

using namespace flipdraw;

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

        int shift = _date_yoff;
        int topInset = shift > 0 ? shift : 0;
        int asc = fontAscent(fi);
        int fontH = fontHeight(fi);
        int glyphH = asc + fontBottomPad(fi) + 1;
        if (fontH < glyphH) fontH = glyphH;
        int needH = topInset + fontH;
        if (needH < (int)_date_h) needH = (int)_date_h;
        int oy = _date_y + (shift < 0 ? shift : 0);
        if (!_date_mask || _date_mask->width() != _date_w || _date_mask->height() != needH){
            _date_mask = std::make_unique<Arduino_Canvas_Mono>(_date_w, needH, nullptr);
            if (_date_mask->begin()){
                _date_mask->setTextWrap(false);
                _date_mask->setUTF8Print(true);
            }
        }
        if (!_date_mask) return;
        _date_mask->fillScreen(0);
        _date_mask->setFont(fonts[fi]);
        _date_mask->setCursor(_date_xoff, topInset + asc);
        _date_mask->print(buf);

        gfx->drawBitmap_bgfade(_date_x, oy, _date_mask->getFramebuffer(),
                               _date_w, needH, _date_color, _date_alpha);
    }
}
