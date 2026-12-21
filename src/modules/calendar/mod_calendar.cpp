#include "mod_calendar.hpp"
#include <time.h>
#include <string.h>
#include <string>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "log.h"
#include "gfx_helpers.hpp"
#include "flipclock_draw.hpp"
#include "fonts.h"
#include "date_format.hpp"
#include "EmbUI.h"

static constexpr const char* T_cal_clock_type = "clock_type";
static constexpr const char* T_cal_24h        = "use24h";
static constexpr const char* T_cal_blink      = "blink_colon";
static constexpr const char* T_cal_auto       = "holiday_auto";
static constexpr const char* T_cal_text       = "holiday_text";
static constexpr const char* T_cal_swap       = "swap_sides";
static constexpr const char* T_cal_full       = "full_calendar";
static constexpr const char* T_cal_date_x     = "date_x";
static constexpr const char* T_cal_date_y     = "date_y";

static constexpr uint32_t CAL_ANIM_MS = 360;
static constexpr uint16_t COL_WHITE   = 0xFFFF;
static constexpr uint16_t COL_RED     = 0xF800;
static constexpr uint16_t COL_GREEN   = 0x07E0;
static constexpr uint16_t COL_YELLOW  = 0xFFE0;
static constexpr uint16_t COL_CARD_LINE = 0x2945; // card border/hinge
// Filled light calendar tiles with black digits (high contrast on LED panel).
static constexpr uint16_t COL_TILE_EVEN  = 0xFFFF; // white
static constexpr uint16_t COL_TILE_ODD   = 0xCE79; // light gray
static constexpr uint16_t COL_TILE_RED_E = 0xF800; // bright red
static constexpr uint16_t COL_TILE_RED_O = 0xE000; // slightly darker red
static constexpr uint16_t COL_HDR_TILE   = 0xCE79;
static constexpr uint16_t COL_TODAY      = 0x07E0; // green highlight

// Calendar screen layout for 128x64 (swap_sides flips left/right blocks):
// clock block 58 px wide, calendar block 70 px wide, bottom line 8 px high.
static constexpr int CAL_X = 58;
static constexpr int CAL_Y_TITLE = 0;
static constexpr int CAL_Y_HDR = 7;
static constexpr int CAL_Y_DAYS = 14;
static constexpr int CAL_CELL_W = 10;
static constexpr int CAL_ROW_H = 7;
static constexpr int CAL_BOTTOM_Y = 56;

// Red days (weekends + holidays/transfers) from calend.ru/work for 2026/2027.
// Bit (day-1) is set for days marked red (col5) in the site's production
// calendar tables. For other years weekends and fixed RF holidays are used.
static const uint32_t kCalRedMasks[2][12] = {
    {0x418307FFu, 0x087060C1u, 0x183061C1u, 0x03060C18u, 0x60C18707u, 0x0C183860u,
     0x03060C18u, 0x3060C183u, 0x060C1830u, 0x4183060Cu, 0x183060C9u, 0x460C1830u},
    {0x60C183FFu, 0x0C703060u, 0x0C1830E0u, 0x0183060Cu, 0x3060C387u, 0x060C3830u,
     0x4183060Cu, 0x183060C1u, 0x03060C18u, 0x60C18306u, 0x0C183078u, 0x43060C18u},
};

// 4x7 digits for the month grid (column bytes, bit0 = top row).
static const uint8_t kCalDigits[10][4] = {
    {0x3E, 0x41, 0x41, 0x7F},
    {0x00, 0x42, 0x7F, 0x40},
    {0x62, 0x51, 0x49, 0x47},
    {0x22, 0x49, 0x49, 0x7F},
    {0x1C, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x79},
    {0x3E, 0x49, 0x49, 0x71},
    {0x01, 0x71, 0x09, 0x07},
    {0x36, 0x49, 0x49, 0x7F},
    {0x06, 0x49, 0x49, 0x7F},
};

static const char* const kCalMonRu[12] = {
    "Янв", "Фев", "Мар", "Апр", "Май", "Июн",
    "Июл", "Авг", "Сен", "Окт", "Ноя", "Дек"
};
static const char* const kCalMonEn[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};
static const char* const kCalWdRu[7] = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"};
static const char* const kCalWdEn[7] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};

namespace {

static int utf8Count(const char* s){
    int n = 0;
    if (!s) return 0;
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p)
        if ((*p & 0xC0) != 0x80) ++n;
    return n;
}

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

static void drawCalDigit(LedFB_GFX* g, uint8_t d, int x, int y, uint16_t c){
    const uint8_t* gl = kCalDigits[d % 10];
    for (int col = 0; col < 4; ++col){
        uint8_t bits = gl[col];
        for (int row = 0; row < 7; ++row)
            if (bits & (1u << row)) gfxh::px(g, x + col, y + row, c);
    }
}

static void drawCalDate(LedFB_GFX* g, int day, int cellX, int y, uint16_t c){
    if (day >= 10){
        drawCalDigit(g, day / 10, cellX, y, c);
        drawCalDigit(g, day % 10, cellX + 5, y, c);
    } else {
        drawCalDigit(g, day, cellX + 2, y, c);
    }
}

// Copy a bit-packed text mask (row-major, MSB first) from source span to gfx.
static void blitMaskSpan(LedFB_GFX* g, int destX, int destY,
                         const uint8_t* fb, int fbW, int srcX,
                         int w, int h, uint16_t color){
    if (!fb || !g) return;
    const int bw = (fbW + 7) / 8;
    for (int j = 0; j < h; ++j){
        const uint8_t* row = fb + j * bw;
        for (int i = 0; i < w; ++i){
            int sx = srcX + i;
            if (sx < 0 || sx >= fbW) continue;
            if (row[sx >> 3] & (0x80 >> (sx & 7)))
                gfxh::px(g, destX + i, destY + j, color);
        }
    }
}

} // namespace

CalendarModule::CalendarModule() : GenericModule(T_calendar, true) {
    _cb.id = (uint32_t)(uintptr_t)this;
    _cb.callback = [this](LedFB_GFX* gfx){ _draw(gfx); };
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
        _reset = true;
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

void CalendarModule::load_cfg(JsonVariantConst cfg){
    {
        std::lock_guard<std::mutex> lock(_mtx);
        int ct = cfg[T_cal_clock_type] | _clock_type;
        if (ct < 0 || ct > 2) ct = 0;
        _clock_type = (uint8_t)ct;
        _use24h = cfg[T_cal_24h] | _use24h;
        _blink_colon = cfg[T_cal_blink] | _blink_colon;
        bool old_auto = _holiday_auto;
        _holiday_auto = cfg[T_cal_auto] | _holiday_auto;
        if (cfg[T_cal_text].is<const char*>())
            _holiday_manual = cfg[T_cal_text].as<const char*>();
        _swap_sides = cfg[T_cal_swap] | _swap_sides;
        _full_calendar = cfg[T_cal_full] | _full_calendar;
        int dx = cfg[T_cal_date_x] | (int)_date_x;
        if (dx < -128) dx = -128;
        if (dx > 128) dx = 128;
        _date_x = (int16_t)dx;
        int dy = cfg[T_cal_date_y] | (int)_date_y;
        if (dy < -16) dy = -16;
        if (dy > 64) dy = 64;
        _date_y = (int16_t)dy;
        _reset = true;
        if (old_auto != _holiday_auto && !_holiday_auto){
            _fetched_holiday = "";
            _fetched_day = -1;
        }
    }
    if (_attached) forceNextIteration();
}

void CalendarModule::generate_cfg(JsonVariant cfg) const{
    cfg[T_cal_clock_type] = _clock_type;
    cfg[T_cal_24h] = _use24h;
    cfg[T_cal_blink] = _blink_colon;
    cfg[T_cal_auto] = _holiday_auto;
    cfg[T_cal_text] = _holiday_manual;
    cfg[T_cal_swap] = _swap_sides;
    cfg[T_cal_full] = _full_calendar;
    cfg[T_cal_date_x] = _date_x;
    cfg[T_cal_date_y] = _date_y;
}

String CalendarModule::_fetch_holiday(const struct tm& t){
    String out;
    char prefix[64];
    snprintf(prefix, sizeof(prefix), "%d %s %d - ",
             t.tm_mday, datefmt::ru_mon_full[(t.tm_mon + 12) % 12], t.tm_year + 1900);

    HTTPClient http;
    http.setTimeout(6000);
    http.begin("http://www.calend.ru/rss/today-holidays.rss");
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

void CalendarModule::_poll(){
    if (!_holiday_auto){
        setInterval(3600000UL);
        return;
    }
    if (!WiFi.isConnected()){
        setInterval(60000UL);
        return;
    }
    time_t now = time(nullptr);
    if (now < 1700000000){
        setInterval(60000UL);
        return;
    }
    struct tm t;
    localtime_r(&now, &t);
    const int daykey = (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
    String fetched = _fetch_holiday(t);
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        if (_fetched_day != daykey){
            _fetched_day = daykey;
            _fetched_holiday = "";
        }
        if (fetched.length()){
            _fetched_holiday = fetched;
            _fetched_day = daykey;
            ok = true;
        }
    }
    setInterval(ok ? 1800000UL : 300000UL);
}

void CalendarModule::_ensure_holiday_mask(const String& text){
    if (_hol_mask && text == _hol_drawn) return;
    _hol_drawn = text;
    int cp = utf8Count(text.c_str());
    _hol_px = cp * 5;
    _hol_mask_w = _hol_px + 8;
    if (_hol_mask_w < 128) _hol_mask_w = 128;
    _hol_mask = std::make_unique<Arduino_Canvas_Mono>(_hol_mask_w, 8, nullptr);
    if (!_hol_mask->begin()) { _hol_mask.reset(); return; }
    _hol_mask->fillScreen(0);
    _hol_mask->setFont(fonts[0]);
    _hol_mask->setUTF8Print(true);
    _hol_mask->setTextWrap(false);
    _hol_mask->setTextColor(0xFFFF);
    _hol_mask->setCursor(2, 7);
    _hol_mask->print(text);
}

void CalendarModule::_draw(LedFB_GFX* gfx){
    if (!gfx) return;
    std::unique_lock<std::mutex> lock(_mtx, std::defer_lock);
    if (!lock.try_lock()) return;

    time_t now_t = time(nullptr);
    struct tm t;
    localtime_r(&now_t, &t);
    const uint32_t nowms = millis();
    const char* lng = embui.getLang();
    const bool ru = (lng && strcmp(lng, "ru") == 0);
    const int W = gfx->width();
    const int H = gfx->height();
    const int clock_x = _swap_sides ? 70 : 0;
    const int cal_x = _swap_sides ? 0 : CAL_X;

    gfx->fillScreen(0);

    const int year = t.tm_year + 1900;
    const int month = t.tm_mon + 1;

    // ---- title (month + year) and weekday header masks ----
    int title_key = ((year * 12 + t.tm_mon) * 2) + (ru ? 1 : 0);
    if (!_title_mask || title_key != _title_key){
        _title_mask = std::make_unique<Arduino_Canvas_Mono>(70, 8, nullptr);
        if (_title_mask->begin()){
            _title_mask->fillScreen(0);
            _title_mask->setFont(fonts[0]);
            _title_mask->setUTF8Print(true);
            _title_mask->setTextWrap(false);
            _title_mask->setTextColor(0xFFFF);
            char title[24];
            snprintf(title, sizeof(title), "%s %d",
                     ru ? kCalMonRu[t.tm_mon] : kCalMonEn[t.tm_mon], year);
            int tw = utf8Count(title) * 5;
            int tx = (70 - tw) / 2;
            if (tx < 0) tx = 0;
            _title_mask->setCursor(tx, 6);
            _title_mask->print(title);
        }
        _title_key = title_key;
    }
    int hdr_key = ru ? 1 : 0;
    if (!_hdr_mask || hdr_key != _hdr_key){
        _hdr_mask = std::make_unique<Arduino_Canvas_Mono>(70, 8, nullptr);
        if (_hdr_mask->begin()){
            _hdr_mask->fillScreen(0);
            _hdr_mask->setFont(fonts[0]);
            _hdr_mask->setUTF8Print(true);
            _hdr_mask->setTextWrap(false);
            _hdr_mask->setTextColor(0xFFFF);
            const char* const* wd = ru ? kCalWdRu : kCalWdEn;
            for (int c = 0; c < 7; ++c){
                _hdr_mask->setCursor(c * CAL_CELL_W, 6);
                _hdr_mask->print(wd[c]);
            }
        }
        _hdr_key = hdr_key;
    }

    if (_full_calendar){
        int hh_disp = t.tm_hour;
        if (!_use24h){
            hh_disp %= 12;
            if (hh_disp == 0) hh_disp = 12;
        }
        int top_key = ((((year * 12 + t.tm_mon) * 2 + (ru ? 1 : 0)) * 24 + hh_disp) * 60 + t.tm_min) * 2 + (_use24h ? 1 : 0);
        if (!_top_full_mask || top_key != _top_full_key){
            _top_full_mask = std::make_unique<Arduino_Canvas_Mono>(128, 8, nullptr);
            if (_top_full_mask->begin()){
                _top_full_mask->fillScreen(0);
                _top_full_mask->setFont(fonts[0]);
                _top_full_mask->setUTF8Print(true);
                _top_full_mask->setTextWrap(false);
                _top_full_mask->setTextColor(0xFFFF);
                char title[24];
                snprintf(title, sizeof(title), "%s %d",
                         ru ? kCalMonRu[t.tm_mon] : kCalMonEn[t.tm_mon], year);
                _top_full_mask->setCursor(1, 6);
                _top_full_mask->print(title);
                char tbuf[8];
                snprintf(tbuf, sizeof(tbuf), "%02d:%02d", hh_disp, t.tm_min);
                int tw = utf8Count(tbuf) * 5;
                int tx = 126 - tw;
                if (tx < 60) tx = 60;
                _top_full_mask->setCursor(tx, 6);
                _top_full_mask->print(tbuf);
            }
            _top_full_key = top_key;
        }
        if (!_hdr_full_mask || hdr_key != _hdr_full_key){
            _hdr_full_mask = std::make_unique<Arduino_Canvas_Mono>(128, 8, nullptr);
            if (_hdr_full_mask->begin()){
                _hdr_full_mask->fillScreen(0);
                _hdr_full_mask->setFont(fonts[0]);
                _hdr_full_mask->setUTF8Print(true);
                _hdr_full_mask->setTextWrap(false);
                _hdr_full_mask->setTextColor(0xFFFF);
                const char* const* wd = ru ? kCalWdRu : kCalWdEn;
                for (int c = 0; c < 7; ++c){
                    _hdr_full_mask->setCursor(5 + c * 18, 6);
                    _hdr_full_mask->print(wd[c]);
                }
            }
            _hdr_full_key = hdr_key;
        }
    }

    if (!_full_calendar){
    // ---- clock block (left or right depending on swap_sides) ----
    int hh = t.tm_hour;
    if (!_use24h){
        hh %= 12;
        if (hh == 0) hh = 12;
    }
    uint8_t dig[4] = {
        (uint8_t)(hh / 10), (uint8_t)(hh % 10),
        (uint8_t)(t.tm_min / 10), (uint8_t)(t.tm_min % 10)
    };
    const bool colon_on = (!_blink_colon || ((nowms / 500U) & 1U) == 0);

    if (_clock_type == 0){
        // Smaller Flip Clock stacked like the digital style: HH cards on the
        // top row, MM cards on the bottom row. Cards 22x17 with 2x digits
        // (10x14); when placed on the right (swap_sides) the block is shifted
        // down leaving the top 12 px free for MQTT sensor lines.
        if (_reset){
            memcpy(_fc_cur, dig, 4);
            memcpy(_fc_from, dig, 4);
            _anim = false;
            _reset = false;
        } else {
            bool changed = false;
            for (int i = 0; i < 4; ++i)
                if (_fc_cur[i] != dig[i]){ changed = true; break; }
            if (changed){
                memcpy(_fc_from, _fc_cur, 4);
                memcpy(_fc_cur, dig, 4);
                _anim_start = nowms;
                _anim = true;
            } else if (_anim && nowms - _anim_start >= CAL_ANIM_MS){
                _anim = false;
            }
        }
        float phase = 1.0f;
        if (_anim){
            uint32_t el = nowms - _anim_start;
            if (el >= CAL_ANIM_MS) _anim = false;
            else phase = (float)el / (float)CAL_ANIM_MS;
        }
        const int top_y = _swap_sides ? 12 : 8;
        for (int i = 0; i < 4; ++i){
            const int cx = clock_x + ((i & 1) ? 30 : 6);
            const int cy = top_y + ((i < 2) ? 0 : 23);
            const int dx = cx + 6;
            const int dy = cy + 1;
            flipdraw::fillRoundRect(gfx, cx, cy, 22, 17, 2, COL_CARD_LINE);
            flipdraw::fillRoundRect(gfx, cx + 1, cy + 1, 20, 15, 1, 0);
            if (_anim && _fc_from[i] != _fc_cur[i])
                flipdraw::drawFlippingDigit(gfx, _fc_from[i], _fc_cur[i], dx, dy, 2,
                                            COL_WHITE, cy, 17, cy + 8, phase);
            else
                flipdraw::drawDigitPart(gfx, _fc_cur[i], dx, dy, 2, COL_WHITE, 0, 64);
            gfxh::hline(gfx, cx + 1, cy + 8, 20, COL_CARD_LINE);
        }
        if (colon_on){
            gfxh::fillRect(gfx, clock_x + 28, top_y + 18, 2, 2, COL_WHITE);
            gfxh::fillRect(gfx, clock_x + 28, top_y + 21, 2, 2, COL_WHITE);
        }
    } else if (_clock_type == 1){
        // Digital clock: HH on top, MM below, 5x7 digits scaled 3x.
        _reset = false;
        const int sc = 3;
        const int x0 = clock_x + 12, x1 = clock_x + 31;
        flipdraw::drawDigitPart(gfx, dig[0], x0, 4, sc, COL_WHITE, 0, 56);
        flipdraw::drawDigitPart(gfx, dig[1], x1, 4, sc, COL_WHITE, 0, 56);
        flipdraw::drawDigitPart(gfx, dig[2], x0, 30, sc, COL_WHITE, 0, 56);
        flipdraw::drawDigitPart(gfx, dig[3], x1, 30, sc, COL_WHITE, 0, 56);
        if (colon_on){
            gfxh::fillRect(gfx, clock_x + 28, 25, 2, 2, COL_YELLOW);
            gfxh::fillRect(gfx, clock_x + 28, 28, 2, 2, COL_YELLOW);
        }
    } else {
        // Mini Tetris clock: 2x3 scale, cubes enter from the very top.
        _reset = false;
        TetrisClock::update(_tet_state, t, nowms, 5);
        TetrisClock::draw_gfx(gfx, _tet_state, t, _swap_sides ? 33 : -36, 4, 2, 3);
    }

    }

    // ---- calendar ----
    const int first = weekdayMon(year, month, 1);
    const int ndays = daysInMonth(year, month);
    const bool have_local = (now_t >= 1700000000);

    if (_full_calendar){
        // Full-width calendar: month/time on top line, 7 x 18 px columns,
        // 5x7 black digits on filled light/red tiles.
        if (_top_full_mask)
            blitMaskSpan(gfx, 0, 0, _top_full_mask->getFramebuffer(), 128, 0, 128, 7, COL_YELLOW);
        for (int c = 0; c < 7; ++c)
            gfxh::fillRect(gfx, 1 + c * 18, CAL_Y_HDR, 17, 7,
                           (c >= 5) ? COL_TILE_RED_E : COL_HDR_TILE);
        if (_hdr_full_mask){
            const uint8_t* fb = _hdr_full_mask->getFramebuffer();
            const int bw = (128 + 7) / 8;
            for (int j = 0; j < 7; ++j)
                for (int i = 0; i < 128; ++i)
                    if (fb[j * bw + (i >> 3)] & (0x80 >> (i & 7)))
                        gfxh::px(gfx, i, CAL_Y_HDR + j, 0);
        }
        for (int week = 0; week < 6; ++week){
            const bool odd = (week & 1) != 0;
            for (int col = 0; col < 7; ++col){
                int day = week * 7 + col - first + 1;
                if (day < 1 || day > ndays) continue;
                const int tx = 1 + col * 18;
                const int ty = CAL_Y_DAYS + week * CAL_ROW_H;
                const bool red = isRedDay(year, month, day);
                const bool today = have_local && (day == t.tm_mday);
                uint16_t bg = red ? (odd ? COL_TILE_RED_O : COL_TILE_RED_E)
                                  : (odd ? COL_TILE_ODD : COL_TILE_EVEN);
                if (today) bg = COL_TODAY;
                gfxh::fillRect(gfx, tx, ty, 17, 7, bg);
                if (day >= 10){
                    flipdraw::drawDigitPart(gfx, day / 10, tx + 3, ty, 1, 0, 0, 64);
                    flipdraw::drawDigitPart(gfx, day % 10, tx + 9, ty, 1, 0, 0, 64);
                } else {
                    flipdraw::drawDigitPart(gfx, day, tx + 6, ty, 1, 0, 0, 64);
                }
            }
        }
    } else {
        if (_title_mask)
            blitMaskSpan(gfx, cal_x, CAL_Y_TITLE, _title_mask->getFramebuffer(),
                         70, 0, 70, 7, COL_YELLOW);
        // Filled weekday header tiles (black labels); weekend tiles red.
        for (int c = 0; c < 7; ++c){
            uint16_t bg = (c >= 5) ? COL_TILE_RED_E : COL_HDR_TILE;
            gfxh::fillRect(gfx, cal_x + c * CAL_CELL_W, CAL_Y_HDR, 9, 7, bg);
        }
        if (_hdr_mask){
            const uint8_t* fb = _hdr_mask->getFramebuffer();
            const int bw = (70 + 7) / 8;
            for (int j = 0; j < 7; ++j)
                for (int i = 0; i < 70; ++i)
                    if (fb[j * bw + (i >> 3)] & (0x80 >> (i & 7)))
                        gfxh::px(gfx, cal_x + i, CAL_Y_HDR + j, 0);
        }
        // Split calendar: every day cell filled (light / red weekends) with
        // black 4x7 digits; alternating shades mark weeks.
        for (int week = 0; week < 6; ++week){
            const bool odd = (week & 1) != 0;
            for (int col = 0; col < 7; ++col){
                int day = week * 7 + col - first + 1;
                if (day < 1 || day > ndays) continue;
                const int tx = cal_x + col * CAL_CELL_W;
                const int ty = CAL_Y_DAYS + week * CAL_ROW_H;
                const bool red = isRedDay(year, month, day);
                const bool today = have_local && (day == t.tm_mday);
                uint16_t bg = red ? (odd ? COL_TILE_RED_O : COL_TILE_RED_E)
                                  : (odd ? COL_TILE_ODD : COL_TILE_EVEN);
                if (today) bg = COL_TODAY;
                gfxh::fillRect(gfx, tx, ty, 9, 7, bg);
                drawCalDate(gfx, day, tx, ty, 0);
            }
        }
    }

    // ---- bottom line: today's holiday / day description ----
    String hol;
    int fetched_day = _fetched_day;
    if (_holiday_auto && fetched_day == (year * 10000 + month * 100 + t.tm_mday) &&
        _fetched_holiday.length()){
        hol = _fetched_holiday;
    } else if (_holiday_manual.length()){
        hol = _holiday_manual;
    } else if (have_local){
        char buf[96];
        if (ru)
            snprintf(buf, sizeof(buf), "%d %s, %s", t.tm_mday,
                     datefmt::ru_mon_full[(t.tm_mon + 12) % 12],
                     datefmt::ru_wday_full[(t.tm_wday + 7) % 7]);
        else
            snprintf(buf, sizeof(buf), "%d %s, %s", t.tm_mday,
                     datefmt::en_mon_full[(t.tm_mon + 12) % 12],
                     datefmt::en_wday_full[(t.tm_wday + 7) % 7]);
        hol = buf;
    }
    if (hol.length()){
        _ensure_holiday_mask(hol);
        if (_hol_mask){
            const uint8_t* fb = _hol_mask->getFramebuffer();
            if (_hol_px <= 124){
                int startX = (128 - _hol_px) / 2 + _date_x;
                blitMaskSpan(gfx, startX, _date_y, fb, _hol_mask_w, 2,
                             _hol_px, 8, COL_YELLOW);
            } else {
                // Ticker enters from the right edge and moves left.
                int total = 128 + _hol_px + 16;
                int off = (int)((nowms * 20UL / 1000UL) % (uint32_t)total);
                blitMaskSpan(gfx, _date_x, _date_y, fb, _hol_mask_w,
                             2 + off - 128, 128, 8, COL_YELLOW);
            }
        }
    }
}
