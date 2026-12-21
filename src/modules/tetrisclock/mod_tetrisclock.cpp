#include "mod_tetrisclock.hpp"
#include <time.h>
#include <string.h>
#include <string>
#include "log.h"
#include "fonts.h"
#include "EmbUI.h"
#include "effects_types.h"

static constexpr const char* T_tc_x     = "x";
static constexpr const char* T_tc_y     = "y";
static constexpr const char* T_tc_scale = "scale";
static constexpr const char* T_tc_speed = "speed";
static constexpr const char* T_tc_date_on   = "date_on";
static constexpr const char* T_tc_date_fmt  = "date_fmt";
static constexpr const char* T_tc_date_style= "date_style";
static constexpr const char* T_tc_date_font = "date_font";
static constexpr const char* T_tc_date_color= "date_color";
static constexpr const char* T_tc_date_x    = "date_x";
static constexpr const char* T_tc_date_y    = "date_y";
static constexpr const char* T_tc_date_xoff = "date_xoff";
static constexpr const char* T_tc_date_yoff = "date_yoff";
static constexpr const char* T_tc_date_mon  = "date_mon";
static constexpr const char* T_tc_date_w    = "date_w";
static constexpr const char* T_tc_date_h    = "date_h";
static constexpr const char* T_tc_date_alpha= "date_alpha";

// локализация даты (RU/EN + месяц полный/сокращённый)
static const char* const _ru_wday_full[7] = {"Воскресенье","Понедельник","Вторник","Среда","Четверг","Пятница","Суббота"};
static const char* const _ru_wday_short[7] = {"Вс","Пн","Вт","Ср","Чт","Пт","Сб"};
static const char* const _ru_mon_full[12] = {"января","февраля","марта","апреля","мая","июня","июля","августа","сентября","октября","ноября","декабря"};
static const char* const _ru_mon_short[12] = {"янв","фев","мар","апр","мая","июн","июл","авг","сен","окт","ноя","дек"};
static const char* const _en_wday_full[7] = {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
static const char* const _en_wday_short[7] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
static const char* const _en_mon_full[12] = {"January","February","March","April","May","June","July","August","September","October","November","December"};
static const char* const _en_mon_short[12] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};

static std::string _date_fmt_loc(const char* fmt, const struct tm& t, bool ru, bool mon_full){
    const char* const* wf = ru ? _ru_wday_full : _en_wday_full;
    const char* const* ws = ru ? _ru_wday_short : _en_wday_short;
    const char* const* mf = ru ? _ru_mon_full : _en_mon_full;
    const char* const* ms = ru ? _ru_mon_short : _en_mon_short;
    std::string out; out.reserve(strlen(fmt) + 32);
    for (const char* p = fmt; *p; ++p){
        if (*p != '%' || !p[1]){ out += *p; continue; }
        char c = p[1];
        const char* rep = nullptr;
        switch (c){
            case 'A': rep = wf[(t.tm_wday+7)%7]; break;
            case 'a': rep = ws[(t.tm_wday+7)%7]; break;
            case 'B': case 'b': case 'h': rep = mon_full ? mf[(t.tm_mon+12)%12] : ms[(t.tm_mon+12)%12]; break;
            case '%': out += "%%"; ++p; continue;
        }
        if (rep){ out += rep; ++p; }
        else { out += '%'; out += c; ++p; }
    }
    return out;
}

TetrisClockModule::TetrisClockModule() : GenericModule(T_tetrisclock, true) {
    _cb.id = (uint32_t)(uintptr_t)this;
    _cb.callback = [this](LedFB_GFX *gfx){ _draw(gfx); };
}

TetrisClockModule::~TetrisClockModule(){ stop(); }

void TetrisClockModule::start(){
    if (_attached) return;
    _state.started = false;
    display.attachOverlay(_cb);
    _attached = true;
    // The overlay only draws the clock blocks and date; start with the empty
    // effect behind it so no unrelated animation mixes into the screen.
    uint32_t eff = e2int(effect_t::empty);
    EVT_POST_DATA(LAMP_SET_EVENTS, e2int(evt::lamp_t::effSwitchTo), &eff, sizeof(eff));
    LOGI(T_tetrisclock, println, "Tetris clock overlay attached");
}

void TetrisClockModule::stop(){
    if (!_attached) return;
    display.detachOverlay(_cb.id);
    _attached = false;
    LOGI(T_tetrisclock, println, "Tetris clock overlay detached");
}

void TetrisClockModule::load_cfg(JsonVariantConst cfg){
    _x = cfg[T_tc_x] | 0;
    _y = cfg[T_tc_y] | 0;
    _scale = cfg[T_tc_scale] | 0;
    _speed = cfg[T_tc_speed] | 5;
    if (_speed < 1) _speed = 1;
    if (_speed > 10) _speed = 10;
    _date_on = cfg[T_tc_date_on] | false;
    _date_style = cfg[T_tc_date_style] | 0;
    strlcpy(_date_fmt, cfg[T_tc_date_fmt] | "%d.%m.%Y", sizeof(_date_fmt));
    _date_font = cfg[T_tc_date_font] | 0;
    _date_color = cfg[T_tc_date_color] | 0xFFFF;
    _date_x = cfg[T_tc_date_x] | 0;
    _date_y = cfg[T_tc_date_y] | 52;
    _date_xoff = cfg[T_tc_date_xoff] | 0;
    _date_yoff = cfg[T_tc_date_yoff] | 0;
    _date_mon_full = (cfg[T_tc_date_mon] | 1) != 0;
    _date_w = cfg[T_tc_date_w] | 128;
    _date_h = cfg[T_tc_date_h] | 8;
    _date_alpha = cfg[T_tc_date_alpha] | 128;

    _date_mask.reset();
    if (_date_on){
        _date_mask = std::make_unique<Arduino_Canvas_Mono>(_date_w, _date_h, nullptr);
        _date_mask->begin();
        _date_mask->setTextWrap(false);
        _date_mask->setUTF8Print(true);
    }
    _state.started = false;   // перерисовать после смены конфигурации
}

void TetrisClockModule::generate_cfg(JsonVariant cfg) const {
    cfg[T_tc_x] = _x;
    cfg[T_tc_y] = _y;
    cfg[T_tc_scale] = _scale;
    cfg[T_tc_speed] = _speed;
    cfg[T_tc_date_on] = _date_on;
    cfg[T_tc_date_style] = _date_style;
    cfg[T_tc_date_fmt] = _date_fmt;
    cfg[T_tc_date_font] = _date_font;
    cfg[T_tc_date_color] = _date_color;
    cfg[T_tc_date_x] = _date_x;
    cfg[T_tc_date_y] = _date_y;
    cfg[T_tc_date_xoff] = _date_xoff;
    cfg[T_tc_date_yoff] = _date_yoff;
    cfg[T_tc_date_mon] = _date_mon_full ? 1 : 0;
    cfg[T_tc_date_w] = _date_w;
    cfg[T_tc_date_h] = _date_h;
    cfg[T_tc_date_alpha] = _date_alpha;
}

void TetrisClockModule::_draw(LedFB_GFX *gfx){
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);

    TetrisClock::update(_state, t, millis(), _speed);
    TetrisClock::draw_gfx(gfx, _state, t, _x, _y, _scale);

    if (_date_on && _date_mask){
        const char* lng = embui.getLang();
        bool ru = (lng && strcmp(lng, "ru") == 0);
        const char* base_fmt = (_date_style == 0) ? "%d %m %Y"
                             : (_date_style == 1) ? "%d %h %a"
                             : _date_fmt;
        std::string dfmt = _date_fmt_loc(base_fmt, t, ru, _date_mon_full);
        char buf[64];
        std::strftime(buf, sizeof(buf), dfmt.c_str(), &t);

        uint8_t fi = _date_font;
        bool cyr = false;
        for (const char* p = buf; *p; ++p) if ((uint8_t)*p >= 0x80){ cyr = true; break; }
        if (ru && cyr && !(fi == 0 || fi == 1 || fi == 2 || fi == 20)) fi = 0;

        _date_mask->fillScreen(0);
        _date_mask->setFont(fonts[fi]);
        _date_mask->setCursor(_date_xoff, fontBaselineY(fi, _date_h, _date_yoff));
        _date_mask->print(buf);

        gfx->drawBitmap_bgfade(_date_x, _date_y, _date_mask->getFramebuffer(), _date_w, _date_h, _date_color, _date_alpha);
    }
}
