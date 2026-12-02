#include "mod_tetrisclock.hpp"
#include <time.h>
#include <string.h>
#include <string>
#include "log.h"
#include "fonts.h"
#include "EmbUI.h"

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

// цвета в RGB565 (как в оригинальном проекте)
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b){
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
static const uint16_t TCOLS[8] = {
    rgb565(255,0,0), rgb565(0,255,0), rgb565(48,73,255), rgb565(255,255,255),
    rgb565(255,255,0), rgb565(0,255,255), rgb565(255,0,255), rgb565(255,96,0)
};

// Сгенерировано из https://github.com/kostya4000/tetris_time (numbers.h)
struct TetrPiece { uint8_t type; uint8_t color; int8_t x; int8_t y; int8_t rot; };
static const TetrPiece TP_0[] = {
    {2,5,4,16,0}, {4,7,2,16,1}, {3,4,0,16,1}, {6,6,1,16,1}, {5,1,4,14,0}, {6,6,0,13,3}, {5,1,4,12,0}, 
    {5,1,0,11,0}, {6,6,4,10,1}, {6,6,0,9,1}, {5,1,1,8,1}, {2,5,3,8,3}, 
};
static const TetrPiece TP_1[] = {
    {2,5,2,16,0}, {3,4,2,15,1}, {3,4,3,13,3}, {2,5,2,11,2}, {0,0,2,8,0}, 
};
static const TetrPiece TP_2[] = {
    {0,0,4,16,0}, {3,4,0,16,1}, {1,2,1,16,3}, {1,2,1,15,0}, {3,4,1,12,2}, {1,2,0,12,1}, {2,5,3,12,3}, 
    {0,0,4,10,0}, {3,4,1,8,0}, {2,5,3,8,3}, {1,2,0,8,1}, 
};
static const TetrPiece TP_3[] = {
    {1,2,3,16,3}, {2,5,0,16,1}, {3,4,1,15,2}, {0,0,4,14,0}, {3,4,1,12,2}, {1,2,0,12,1}, {3,4,5,12,3}, 
    {2,5,3,11,0}, {3,4,1,8,0}, {1,2,0,8,1}, {2,5,3,8,3}, 
};
static const TetrPiece TP_4[] = {
    {0,0,4,16,0}, {0,0,4,14,0}, {3,4,1,12,0}, {1,2,0,12,1}, {2,5,0,10,0}, {2,5,3,12,3}, {3,4,4,10,3}, 
    {2,5,0,9,2}, {3,4,5,10,1}, 
};
static const TetrPiece TP_5[] = {
    {0,0,0,16,0}, {2,5,2,16,1}, {2,5,3,15,0}, {3,4,5,16,1}, {3,4,1,12,0}, {1,2,0,12,1}, {2,5,3,12,3}, 
    {0,0,0,10,0}, {3,4,1,8,2}, {1,2,0,8,1}, {2,5,3,8,3}, 
};
static const TetrPiece TP_6[] = {
    {2,5,0,16,1}, {5,1,2,16,1}, {6,6,0,15,3}, {6,6,4,16,3}, {5,1,4,14,0}, {3,4,1,12,2}, {2,5,0,13,2}, 
    {3,4,2,11,0}, {0,0,0,10,0}, {3,4,1,8,0}, {1,2,0,8,1}, {2,5,3,8,3}, 
};
static const TetrPiece TP_7[] = {
    {0,0,4,16,0}, {1,2,4,14,0}, {3,4,5,13,1}, {2,5,4,11,2}, {3,4,1,8,2}, {2,5,3,8,3}, {1,2,0,8,1}, 
};
static const TetrPiece TP_8[] = {
    {3,4,1,16,0}, {6,6,0,16,1}, {3,4,5,16,1}, {1,2,2,15,3}, {4,7,0,14,0}, {1,2,1,12,3}, {6,6,4,13,1}, 
    {2,5,0,11,1}, {4,7,0,10,0}, {4,7,4,11,0}, {5,1,0,8,1}, {5,1,2,8,1}, {1,2,4,9,2}, 
};
static const TetrPiece TP_9[] = {
    {0,0,0,16,0}, {3,4,2,16,0}, {1,2,2,15,3}, {1,2,4,15,2}, {3,4,1,12,2}, {3,4,5,12,3}, {5,1,0,12,0}, 
    {1,2,2,11,3}, {5,1,4,9,0}, {6,6,0,10,1}, {5,1,0,8,1}, {6,6,2,8,2}, 
};
static const TetrPiece* const TP_DATA[10] = { TP_0,TP_1,TP_2,TP_3,TP_4,TP_5,TP_6,TP_7,TP_8,TP_9 };
static const uint8_t TP_SIZE[10] = { sizeof(TP_0)/sizeof(TP_0[0]), sizeof(TP_1)/sizeof(TP_1[0]), sizeof(TP_2)/sizeof(TP_2[0]), sizeof(TP_3)/sizeof(TP_3[0]), sizeof(TP_4)/sizeof(TP_4[0]), sizeof(TP_5)/sizeof(TP_5[0]), sizeof(TP_6)/sizeof(TP_6[0]), sizeof(TP_7)/sizeof(TP_7[0]), sizeof(TP_8)/sizeof(TP_8[0]), sizeof(TP_9)/sizeof(TP_9[0]) };


static inline void tpx(LedFB_GFX* g, int sc, int gx, int gy, int x, int y, uint16_t c){
    if (x < 0 || y < 0) return;
    int sx = gx + x * sc;
    int sy = gy + (y - 8) * sc;
    for (int dy = 0; dy < sc; ++dy)
        for (int dx = 0; dx < sc; ++dx)
            g->drawPixel(sx + dx, sy + dy, c);
}

static void tshape(LedFB_GFX* g, int sc, int gx, int gy, int type, uint16_t c, int x, int y, int rot){
    if (type == 0){
        tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x+1,y-1,c);
    } else if (type == 1){
        if (rot==0){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x,y-2,c); }
        if (rot==1){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x+2,y-1,c); }
        if (rot==2){ tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x+1,y-2,c); tpx(g,sc,gx,gy,x,y-2,c); }
        if (rot==3){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x+2,y,c); tpx(g,sc,gx,gy,x+2,y-1,c); }
    } else if (type == 2){
        if (rot==0){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x+1,y-2,c); }
        if (rot==1){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x+2,y,c); tpx(g,sc,gx,gy,x,y-1,c); }
        if (rot==2){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x,y-2,c); tpx(g,sc,gx,gy,x+1,y-2,c); }
        if (rot==3){ tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x+2,y-1,c); tpx(g,sc,gx,gy,x+2,y,c); }
    } else if (type == 3){
        if (rot==0 || rot==2){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x+2,y,c); tpx(g,sc,gx,gy,x+3,y,c); }
        if (rot==1 || rot==3){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x,y-2,c); tpx(g,sc,gx,gy,x,y-3,c); }
    } else if (type == 4){
        if (rot==0 || rot==2){ tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x,y-2,c); }
        if (rot==1 || rot==3){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x+2,y-1,c); }
    } else if (type == 5){
        if (rot==0 || rot==2){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x+1,y-2,c); }
        if (rot==1 || rot==3){ tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x+2,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x+1,y-1,c); }
    } else if (type == 6){
        if (rot==0){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x+2,y,c); tpx(g,sc,gx,gy,x+1,y-1,c); }
        if (rot==1){ tpx(g,sc,gx,gy,x,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x,y-2,c); tpx(g,sc,gx,gy,x+1,y-1,c); }
        if (rot==2){ tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x+2,y-1,c); }
        if (rot==3){ tpx(g,sc,gx,gy,x+1,y,c); tpx(g,sc,gx,gy,x,y-1,c); tpx(g,sc,gx,gy,x+1,y-1,c); tpx(g,sc,gx,gy,x+1,y-2,c); }
    }
}

static void tblock(LedFB_GFX* g, int sc, int gx, int gy, int x, int y, int w, int h, uint16_t c){
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
            tpx(g, sc, gx, gy, x+i, y+j, c);
}

TetrisClockModule::TetrisClockModule() : GenericModule(T_tetrisclock, true) {
    _cb.id = (uint32_t)(uintptr_t)this;
    _cb.callback = [this](LedFB_GFX *gfx){ _draw(gfx); };
}

TetrisClockModule::~TetrisClockModule(){ stop(); }

void TetrisClockModule::start(){
    if (_attached) return;
    _last_min = 255;
    display.attachOverlay(_cb);
    _attached = true;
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
    _last_min = 255;   // перерисовать после смены конфигурации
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
    cfg[T_tc_date_mon] = _date_mon_full ? 1 : 0;
    cfg[T_tc_date_w] = _date_w;
    cfg[T_tc_date_h] = _date_h;
    cfg[T_tc_date_alpha] = _date_alpha;
}

void TetrisClockModule::_draw(LedFB_GFX *gfx){
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);

    const int W = gfx->width();
    const int H = gfx->height();
    int sc = _scale;
    if (!sc){
        sc = W / 32;
        int hs = H / 16;
        if (hs < sc) sc = hs;
        if (sc < 1) sc = 1;
    }
    const int gx = _x + (W - 32 * sc) / 2;
    const int gy = _y + (H - 8 * sc) / 2;

    uint8_t nd[4] = {
        (uint8_t)(t.tm_hour / 10), (uint8_t)(t.tm_hour % 10),
        (uint8_t)(t.tm_min / 10),  (uint8_t)(t.tm_min % 10)
    };

    if ((uint8_t)t.tm_min != _last_min){
        _last_min = t.tm_min;
        for (int i = 0; i < 4; ++i){
            if (nd[i] != _digits[i]){
                _digits[i] = nd[i];
                _block[i] = 0;
                _fall[i] = 0;
            }
        }
        _next_step = millis();
    }

    const uint32_t step_ms = 250 / _speed;
    if ((int32_t)(millis() - _next_step) >= 0){
        _next_step += step_ms;
        for (int i = 0; i < 4; ++i){
            uint8_t cnt = TP_SIZE[_digits[i]];
            if (_block[i] < cnt){
                _fall[i]++;
                if (_fall[i] > (uint8_t)TP_DATA[_digits[i]][_block[i]].y){
                    _fall[i] = 0;
                    _block[i]++;
                }
            }
        }
    }

    for (int i = 0; i < 4; ++i){
        uint8_t cnt = TP_SIZE[_digits[i]];
        const TetrPiece* tab = TP_DATA[_digits[i]];
        int xshift = (i == 0) ? 1 : (i == 1) ? 8 : (i == 2) ? 18 : 25;

        for (int k = 0; k < _block[i] && k < cnt; ++k)
            tshape(gfx, sc, gx, gy, tab[k].type, TCOLS[tab[k].color], tab[k].x + xshift, tab[k].y - 1, tab[k].rot);

        if (_block[i] < cnt){
            const TetrPiece& p = tab[_block[i]];
            uint8_t rot = p.rot;
            if (rot == 1 && _fall[i] < (int)(p.y / 2)) rot = 0;
            if (rot == 2){ if (_fall[i] < (int)(p.y / 3)) rot = 0; if (_fall[i] < (int)(p.y / 3 * 2)) rot = 1; }
            if (rot == 3){ if (_fall[i] < (int)(p.y / 4)) rot = 0; if (_fall[i] < (int)(p.y / 4 * 2)) rot = 1; if (_fall[i] < (int)(p.y / 4 * 3)) rot = 2; }
            tshape(gfx, sc, gx, gy, p.type, TCOLS[p.color], p.x + xshift, (int)_fall[i] - 1, rot);
        }
    }

    if (t.tm_sec & 1){
        tblock(gfx, sc, gx, gy, 15, 8,  2, 2, TCOLS[3]);
        tblock(gfx, sc, gx, gy, 15, 12, 2, 2, TCOLS[3]);
    }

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
        _date_mask->setCursor(0, _date_h - 1);
        _date_mask->print(buf);

        gfx->drawBitmap_bgfade(_date_x, _date_y, _date_mask->getFramebuffer(), _date_w, _date_h, _date_color, _date_alpha);
    }
}
