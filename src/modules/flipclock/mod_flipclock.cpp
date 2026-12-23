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
static constexpr const char* T_flip_scale   = "scale";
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
    _st.reset = true;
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
    int sc = cfg[T_flip_scale] | (int)_scale;
    if (sc < 0) sc = 0;
    if (sc > 8) sc = 8;
    _scale = (uint8_t)sc;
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
    _st.reset = true;
}

void FlipClockModule::generate_cfg(JsonVariant cfg) const{
    cfg[T_flip_seconds] = _show_seconds;
    cfg[T_flip_24h] = _use24h;
    cfg[T_flip_blink] = _blink_colon;
    cfg[T_flip_scale] = _scale;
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
    std::lock_guard<std::mutex> lock(_mtx);

    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);

    const uint32_t nowms = millis();
    const int W = gfx->width();
    const int H = gfx->height();

    float phase = flipdraw::updateClockState(_st, t, _show_seconds, _use24h, nowms);
    flipdraw::ClockLayout L = flipdraw::makeClockLayout(W, H, _show_seconds, _date_on, _scale);
    flipdraw::drawClock(gfx, L, _st, phase, _blink_colon, nowms,
                        _color_txt, _color_card, _color_bg, _pos_x, _pos_y);

    if (_date_on){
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
        if (needH > H) needH = H;
        int oy = _date_y + (shift < 0 ? shift : 0);
        // 64x32 (and other small panels): the legacy default date_y=52 is
        // outside the screen, anchor it to the bottom instead.
        if (oy < 0 || oy + needH > H){
            oy = H - needH;
            if (oy < 0) oy = 0;
        }
        int dx = _date_x;
        if (dx < 0) dx = 0;
        if (dx >= W) return;
        int drawW = _date_w;
        if (dx + drawW > W) drawW = W - dx;
        if (drawW < 8) return;

        if (!_date_mask || _date_mask->width() != drawW || _date_mask->height() != needH){
            _date_mask = std::make_unique<Arduino_Canvas_Mono>(drawW, needH, nullptr);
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

        gfx->drawBitmap_bgfade(dx, oy, _date_mask->getFramebuffer(),
                               drawW, needH, _date_color, _date_alpha);
    }
}
