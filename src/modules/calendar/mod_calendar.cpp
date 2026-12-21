#include "mod_calendar.hpp"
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
#include "fonts.h"
#include "date_format.hpp"
#include "EmbUI.h"
#include "embuifs.hpp"

static constexpr const char* T_cal_24h    = "use24h";
static constexpr const char* T_cal_blink  = "blink_colon";
static constexpr const char* T_cal_auto   = "holiday_auto";
static constexpr const char* T_cal_text   = "holiday_text";
static constexpr const char* T_cal_dpx    = "date_pos_x";
static constexpr const char* T_cal_dpy    = "date_pos_y";

static constexpr uint16_t COL_WHITE = 0xFFFF;
static constexpr uint16_t COL_SOFT  = 0xBDF7; // light gray/blue for secondary text
static constexpr uint16_t COL_DOT   = 0x7BEF; // dotted separators
static constexpr uint16_t COL_RED   = 0xF800;
static constexpr uint16_t COL_BLUE  = 0x04FF; // today outline / water drops
static constexpr uint16_t COL_YELLOW= 0xFFE0;

static constexpr int LEFT_W  = 50;   // left panel x=0..49
static constexpr int DIV_X   = 50;   // dotted vertical divider
static constexpr int RIGHT_X = 51;   // right panel x=51..127 (77 px)
static constexpr int CELL_W  = 11;   // calendar column pitch
static constexpr int DAY_Y   = 15;   // first week row
static constexpr int BOTTOM_Y= 57;   // holiday ticker (7 px high)

// Full month names (nominative) for the calendar title.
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

// Compact 3x5 digits (column bytes, bit0 = top row) for weather temperatures.
static const uint8_t kDigits3x5[10][3] = {
    {0x1F, 0x11, 0x1F}, {0x12, 0x1F, 0x10}, {0x1D, 0x15, 0x17},
    {0x15, 0x15, 0x1F}, {0x07, 0x04, 0x1F}, {0x17, 0x15, 0x1D},
    {0x1F, 0x15, 0x1D}, {0x01, 0x01, 0x1F}, {0x1F, 0x15, 0x1F},
    {0x17, 0x15, 0x1F},
};

// 12x7 cloud bitmap (12-bit rows).
static const uint16_t kCloudRows[7] = {
    0x0F0, 0x3FC, 0x7FE, 0xFFF, 0xFFF, 0x7FE, 0x3FC
};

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

static void dottedHLine(LedFB_GFX* g, int x, int y, int w, uint16_t c){
    for (int i = 0; i < w; i += 2) gfxh::px(g, x + i, y, c);
}

static void dottedVLine(LedFB_GFX* g, int x, int y, int h, uint16_t c){
    for (int j = 0; j < h; j += 2) gfxh::px(g, x, y + j, c);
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

static void drawChevronLeft(LedFB_GFX* g, int x, int y, uint16_t c){
    gfxh::px(g, x + 2, y, c);
    gfxh::px(g, x + 1, y + 1, c);
    gfxh::px(g, x,     y + 2, c);
    gfxh::px(g, x + 1, y + 3, c);
    gfxh::px(g, x + 2, y + 4, c);
}

static void drawChevronRight(LedFB_GFX* g, int x, int y, uint16_t c){
    gfxh::px(g, x,     y, c);
    gfxh::px(g, x + 1, y + 1, c);
    gfxh::px(g, x + 2, y + 2, c);
    gfxh::px(g, x + 1, y + 3, c);
    gfxh::px(g, x,     y + 4, c);
}

// Draw a 5x7 glyph from the shared digit table scaled sx/sy.
static void drawDigitScaled(LedFB_GFX* g, uint8_t d, int x, int y, int sx, int sy, uint16_t c){
    const uint8_t* gl = flipdraw::kDigits[d % 10];
    for (int col = 0; col < 5; ++col){
        uint8_t bits = gl[col];
        for (int row = 0; row < 7; ++row)
            if (bits & (1u << row))
                gfxh::fillRect(g, x + col * sx, y + row * sy, sx, sy, c);
    }
}

static void drawSmallDigit(LedFB_GFX* g, uint8_t d, int x, int y, uint16_t c){
    const uint8_t* gl = kDigits3x5[d % 10];
    for (int col = 0; col < 3; ++col){
        uint8_t bits = gl[col];
        for (int row = 0; row < 5; ++row)
            if (bits & (1u << row)) gfxh::px(g, x + col, y + row, c);
    }
}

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

static void drawCloud(LedFB_GFX* g, int x, int y, uint16_t c){
    for (int j = 0; j < 7; ++j){
        uint16_t bits = kCloudRows[j];
        for (int i = 0; i < 12; ++i)
            if (bits & (1u << (11 - i))) gfxh::px(g, x + i, y + j, c);
    }
}

static void drawSun(LedFB_GFX* g, int cx, int cy, uint16_t c){
    gfxh::fillCircle(g, cx, cy, 2, c);
    gfxh::px(g, cx, cy - 4, c);
    gfxh::px(g, cx, cy + 4, c);
    gfxh::px(g, cx - 4, cy, c);
    gfxh::px(g, cx + 4, cy, c);
    gfxh::px(g, cx - 3, cy - 3, c);
    gfxh::px(g, cx + 3, cy - 3, c);
    gfxh::px(g, cx - 3, cy + 3, c);
    gfxh::px(g, cx + 3, cy + 3, c);
}

static void drawMoon(LedFB_GFX* g, int cx, int cy, uint16_t c){
    gfxh::fillCircle(g, cx, cy, 4, c);
    gfxh::fillCircle(g, cx + 2, cy - 1, 3, 0);
}

static void drawWeatherIcon(LedFB_GFX* g, int x, int y, int id, bool night){
    // Icon box 12x12 at (x,y)
    if (id >= 200 && id < 300){             // thunderstorm
        drawCloud(g, x, y, COL_WHITE);
        gfxh::line(g, x + 7, y + 7, x + 4, y + 11, COL_YELLOW);
        gfxh::line(g, x + 4, y + 11, x + 8, y + 11, COL_YELLOW);
        return;
    }
    if (id >= 300 && id < 600){             // rain / drizzle
        drawCloud(g, x, y, COL_WHITE);
        gfxh::vline(g, x + 3, y + 8, 3, COL_BLUE);
        gfxh::vline(g, x + 6, y + 8, 3, COL_BLUE);
        gfxh::vline(g, x + 9, y + 8, 3, COL_BLUE);
        return;
    }
    if (id >= 600 && id < 700){             // snow
        drawCloud(g, x, y, COL_WHITE);
        gfxh::px(g, x + 3, y + 9, COL_WHITE);
        gfxh::px(g, x + 6, y + 10, COL_WHITE);
        gfxh::px(g, x + 9, y + 9, COL_WHITE);
        return;
    }
    if (id >= 700 && id < 800){             // fog / wind
        gfxh::hline(g, x + 1, y + 2, 10, COL_SOFT);
        gfxh::hline(g, x, y + 5, 12, COL_WHITE);
        gfxh::hline(g, x + 2, y + 8, 9, COL_SOFT);
        return;
    }
    if (id == 800){
        if (night) drawMoon(g, x + 6, y + 6, COL_SOFT);
        else drawSun(g, x + 6, y + 6, COL_YELLOW);
        return;
    }
    if (id == 801 || id == 802){            // partly cloudy
        if (night) drawMoon(g, x + 8, y + 3, COL_SOFT);
        else drawSun(g, x + 8, y + 3, COL_YELLOW);
        drawCloud(g, x, y + 4, COL_WHITE);
        return;
    }
    drawCloud(g, x, y + 2, COL_WHITE);      // overcast
}

// 3x5 digit scaled 2x2 (6x10 px).
static void drawTempDigit2x(LedFB_GFX* g, uint8_t d, int x, int y, uint16_t c){
    const uint8_t* gl = kDigits3x5[d % 10];
    for (int col = 0; col < 3; ++col){
        uint8_t bits = gl[col];
        for (int row = 0; row < 5; ++row)
            if (bits & (1u << row))
                gfxh::fillRect(g, x + col * 2, y + row * 2, 2, 2, c);
    }
}

static void drawTempCurrent(LedFB_GFX* g, int x, int y, int val, uint16_t c){
    bool neg = val < 0;
    if (val < -99) val = -99;
    if (val > 99) val = 99;
    int av = neg ? -val : val;
    if (neg){
        gfxh::fillRect(g, x, y + 4, 3, 2, c);
        x += 4;
    }
    if (av >= 10){
        drawTempDigit2x(g, av / 10, x, y, c);
        x += 6;
    }
    drawTempDigit2x(g, av % 10, x, y, c);
    x += 6;
    // small degree ring (3x3)
    gfxh::px(g, x + 1, y + 1, c); gfxh::px(g, x + 2, y + 1, c);
    gfxh::px(g, x + 1, y + 2, c); gfxh::px(g, x + 2, y + 3, c);
    gfxh::px(g, x + 1, y + 3, c);
}

static void drawTempSmall(LedFB_GFX* g, int x, int y, int val, uint16_t c){
    bool neg = val < 0;
    if (val < -99) val = -99;
    if (val > 99) val = 99;
    int av = neg ? -val : val;
    if (neg){
        gfxh::fillRect(g, x, y + 2, 2, 1, c);
        x += 3;
    }
    if (av >= 10){
        drawSmallDigit(g, av / 10, x, y, c);
        x += 4;
    }
    drawSmallDigit(g, av % 10, x, y, c);
    x += 3;
    // tiny degree (2x2 ring)
    gfxh::px(g, x, y, c);
    gfxh::px(g, x + 1, y, c);
    gfxh::px(g, x, y + 1, c);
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
    JsonDocument wcfg;
    if (embuifs::deserializeFile(wcfg, "/weather.json"))
        return false;

    JsonArray profiles = wcfg["profiles"].as<JsonArray>();
    if (profiles.isNull() || profiles.size() == 0)
        return false;

    int lp = wcfg["last_profile"] | 0;
    JsonObject wc = profiles[(lp >= 0 && lp < (int)profiles.size()) ? lp : 0]["cfg"].as<JsonObject>();
    uint32_t city = wc["cityid"] | 0u;
    const char* apikey = wc["apikey"] | "";
    if (!city || !apikey || !*apikey){
        for (JsonVariant p : profiles){
            JsonObject c = p["cfg"].as<JsonObject>();
            uint32_t cid = c["cityid"] | 0u;
            const char* key = c["apikey"] | "";
            if (cid && key && *key){
                city = cid;
                apikey = key;
                break;
            }
        }
    }
    if (!city || !apikey || !*apikey) return false;

    String url;
    url.reserve(160);
    url += "http://api.openweathermap.org/data/2.5/weather?units=metric&lang=ru&id=";
    url += city;
    url += "&APPID=";
    url += apikey;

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

    bool need_hol = false;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        need_hol = _holiday_auto && (_fetched_day != daykey || _fetched_holiday.isEmpty());
    }
    if (need_hol){
        String fetched = _fetch_holiday(t);
        std::lock_guard<std::mutex> lock(_mtx);
        if (fetched.length()){
            _fetched_holiday = fetched;
            _fetched_day = daykey;
        } else {
            // Do not keep showing yesterday's holiday after a day change.
            if (_fetched_day != daykey){
                _fetched_holiday = "";
                _fetched_day = daykey;
            }
        }
    }

    bool need_w = false;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        need_w = !_w_valid || (uint32_t)now - _w_last >= 900u;
    }
    if (need_w){
        _fetch_weather(); // on failure keeps the last good snapshot, if any
        std::lock_guard<std::mutex> lock(_mtx);
        _w_last = (uint32_t)now;
    }

    setInterval(300000UL); // wake every 5 min; actual weather refresh ~15 min
}

void CalendarModule::_ensure_holiday_mask(const String& text){
    if (_hol_mask && text == _hol_drawn) return;
    _hol_drawn = text;
    int cp = utf8Count(text.c_str());
    _hol_px = cp * 5;
    _hol_mask_w = _hol_px + 8;
    if (_hol_mask_w < 77) _hol_mask_w = 77;
    _hol_mask = std::make_unique<Arduino_Canvas_Mono>(_hol_mask_w, 7, nullptr);
    if (!_hol_mask->begin()) { _hol_mask.reset(); return; }
    _hol_mask->fillScreen(0);
    _hol_mask->setFont(fonts[0]);
    _hol_mask->setUTF8Print(true);
    _hol_mask->setTextWrap(false);
    _hol_mask->setTextColor(0xFFFF);
    _hol_mask->setCursor(2, 6);
    _hol_mask->print(text);
}

void CalendarModule::_draw_weather(LedFB_GFX* gfx) const{
    // Weather icon 12x12 at x=0, y=33; current temp at x=12, y=35;
    // high/low right column x=31..47 (red up triangle, blue down triangle).
    drawWeatherIcon(gfx, 0, 33, _w_valid ? _w_id : 801, _w_night);
    if (_w_valid){
        int temp = (int)lroundf(_w_temp);
        drawTempCurrent(gfx, 12, 35, temp, COL_WHITE);
        gfxh::fillTriangle(gfx, 32, 34, 31, 37, 33, 37, COL_RED);
        drawTempSmall(gfx, 35, 34, (int)lroundf(_w_tmax), COL_RED);
        gfxh::fillTriangle(gfx, 31, 40, 33, 40, 32, 43, COL_BLUE);
        drawTempSmall(gfx, 35, 39, (int)lroundf(_w_tmin), COL_BLUE);
    } else {
        gfxh::fillRect(gfx, 12, 39, 3, 2, COL_WHITE);
        gfxh::fillRect(gfx, 17, 39, 3, 2, COL_WHITE);
        gfxh::px(gfx, 23, 36, COL_WHITE);
        gfxh::px(gfx, 24, 36, COL_WHITE);
        gfxh::px(gfx, 23, 37, COL_WHITE);
        gfxh::px(gfx, 24, 38, COL_WHITE);
        gfxh::px(gfx, 23, 38, COL_WHITE);
    }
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
    const int year = t.tm_year + 1900;
    const int month = t.tm_mon + 1;
    const bool have_local = (now_t >= 1700000000);

    gfx->fillScreen(0);

    // ---- left: big clock (5x7 glyphs scaled 2x3) ----
    int hh = t.tm_hour;
    if (!_use24h){
        hh %= 12;
        if (hh == 0) hh = 12;
    }
    const uint8_t dig[4] = {
        (uint8_t)(hh / 10), (uint8_t)(hh % 10),
        (uint8_t)(t.tm_min / 10), (uint8_t)(t.tm_min % 10)
    };
    static const int16_t bx[4] = {1, 12, 27, 38};
    for (int i = 0; i < 4; ++i)
        drawDigitScaled(gfx, dig[i], bx[i], 1, 2, 3, COL_WHITE);
    if (!_blink_colon || ((nowms / 500U) & 1U) == 0){
        gfxh::fillRect(gfx, 23, 7, 3, 3, COL_WHITE);
        gfxh::fillRect(gfx, 23, 14, 3, 3, COL_WHITE);
    }

    // ---- left: date line ("Вт, 16 дек") ----
    int date_key = ((year * 12 + t.tm_mon) * 32 + t.tm_mday) * 2 + (ru ? 1 : 0);
    if (!_date_mask || date_key != _date_key){
        _date_mask = std::make_unique<Arduino_Canvas_Mono>(50, 8, nullptr);
        if (_date_mask->begin()){
            _date_mask->fillScreen(0);
            _date_mask->setFont(fonts[0]);
            _date_mask->setUTF8Print(true);
            _date_mask->setTextWrap(false);
            _date_mask->setTextColor(0xFFFF);
            char buf[48];
            if (ru)
                snprintf(buf, sizeof(buf), "%s, %d %s",
                         kWdShortRu[(t.tm_wday + 7) % 7], t.tm_mday,
                         kMonthShortRu[(t.tm_mon + 12) % 12]);
            else
                snprintf(buf, sizeof(buf), "%s %d %s",
                         kWdShortEn[(t.tm_wday + 7) % 7], t.tm_mday,
                         kMonthShortEn[(t.tm_mon + 12) % 12]);
            int tw = utf8Count(buf) * 5;
            int tx = (LEFT_W - tw) / 2;
            if (tx < 0) tx = 0;
            _date_mask->setCursor(tx, 6);
            _date_mask->print(buf);
        }
        _date_key = date_key;
    }
    if (_date_mask)
        blitMaskSpan(gfx, _date_pos_x, _date_pos_y, _date_mask->getFramebuffer(),
                     50, 0, 50, 7, COL_SOFT);

    // ---- left: dotted separators + weather ----
    dottedHLine(gfx, 0, 31, LEFT_W, COL_DOT);
    _draw_weather(gfx);
    dottedHLine(gfx, 0, 49, LEFT_W, COL_DOT);
    // rows 50..63 on the left stay free for the MQTT sensors overlay.

    // ---- dotted vertical divider ----
    dottedVLine(gfx, DIV_X, 0, 64, COL_DOT);

    // ---- right: month title + weekday header ----
    int title_key = ((year * 12 + t.tm_mon) * 2) + (ru ? 1 : 0);
    if (!_title_mask || title_key != _title_key){
        _title_mask = std::make_unique<Arduino_Canvas_Mono>(77, 8, nullptr);
        if (_title_mask->begin()){
            _title_mask->fillScreen(0);
            _title_mask->setFont(fonts[0]);
            _title_mask->setUTF8Print(true);
            _title_mask->setTextWrap(false);
            _title_mask->setTextColor(0xFFFF);
            char title[32];
            snprintf(title, sizeof(title), "%s %d",
                     ru ? kMonRu[t.tm_mon] : kMonEn[t.tm_mon], year);
            int tw = utf8Count(title) * 5;
            _title_px = tw;
            int tx = (77 - tw) / 2;
            if (tx < 0) tx = 0;
            _title_mask->setCursor(tx, 6);
            _title_mask->print(title);
        }
        _title_key = title_key;
    }
    int hdr_key = ru ? 1 : 0;
    if (!_hdr_mask || hdr_key != _hdr_key){
        _hdr_mask = std::make_unique<Arduino_Canvas_Mono>(77, 8, nullptr);
        if (_hdr_mask->begin()){
            _hdr_mask->fillScreen(0);
            _hdr_mask->setFont(fonts[0]);
            _hdr_mask->setUTF8Print(true);
            _hdr_mask->setTextWrap(false);
            _hdr_mask->setTextColor(0xFFFF);
            const char* const* wd = ru ? kWdHeadRu : kWdHeadEn;
            for (int c = 0; c < 7; ++c){
                _hdr_mask->setCursor(c * CELL_W + 1, 6);
                _hdr_mask->print(wd[c]);
            }
        }
        _hdr_key = hdr_key;
    }
    if (_title_mask)
        blitMaskSpan(gfx, RIGHT_X, 0, _title_mask->getFramebuffer(), 77, 0, 77, 7, COL_WHITE);
    if (_title_px <= 65){
        drawChevronLeft(gfx, RIGHT_X + 1, 1, COL_SOFT);
        drawChevronRight(gfx, RIGHT_X + 73, 1, COL_SOFT);
    }
    if (_hdr_mask){
        const uint8_t* fb = _hdr_mask->getFramebuffer();
        const int bw = (77 + 7) / 8;
        for (int j = 0; j < 7; ++j)
            for (int i = 0; i < 77; ++i)
                if (fb[j * bw + (i >> 3)] & (0x80 >> (i & 7))){
                    int col = i / CELL_W;
                    gfxh::px(gfx, RIGHT_X + i, 7 + j,
                             (col >= 5) ? COL_RED : COL_SOFT);
                }
    }
    dottedHLine(gfx, RIGHT_X, 14, 77, COL_DOT);

    // ---- right: month grid, white/red 5x7 digits on black ----
    const int first = weekdayMon(year, month, 1);
    const int ndays = daysInMonth(year, month);
    for (int week = 0; week < 6; ++week){
        for (int col = 0; col < 7; ++col){
            int day = week * 7 + col - first + 1;
            if (day < 1 || day > ndays) continue;
            const int cx = RIGHT_X + col * CELL_W;
            const int cy = DAY_Y + week * 7;
            const bool red = isRedDay(year, month, day);
            const bool today = have_local && (day == t.tm_mday);
            if (today)
                roundRectOutline(gfx, cx - 1, cy, 12, 7, 2, COL_BLUE);
            uint16_t color = red ? COL_RED : COL_WHITE;
            if (day >= 10){
                flipdraw::drawDigitPart(gfx, day / 10, cx, cy, 1, color, 0, 64);
                flipdraw::drawDigitPart(gfx, day % 10, cx + 5, cy, 1, color, 0, 64);
            } else {
                flipdraw::drawDigitPart(gfx, day, cx + 3, cy, 1, color, 0, 64);
            }
        }
    }

    // ---- right bottom: today's holiday / day ticker ----
    String hol;
    if (_holiday_auto && _fetched_day == (year * 10000 + month * 100 + t.tm_mday) &&
        _fetched_holiday.length()){
        hol = _fetched_holiday;
    } else if (_holiday_manual.length()){
        hol = _holiday_manual;
    } else if (have_local){
        char buf[64];
        if (ru)
            snprintf(buf, sizeof(buf), "%d %s", t.tm_mday,
                     datefmt::ru_mon_full[(t.tm_mon + 12) % 12]);
        else
            snprintf(buf, sizeof(buf), "%d %s", t.tm_mday,
                     datefmt::en_mon_full[(t.tm_mon + 12) % 12]);
        hol = buf;
    }
    if (hol.length()){
        _ensure_holiday_mask(hol);
        if (_hol_mask){
            const uint8_t* fb = _hol_mask->getFramebuffer();
            if (_hol_px <= 73){
                int startX = RIGHT_X + (77 - _hol_px) / 2;
                blitMaskSpan(gfx, startX, BOTTOM_Y, fb, _hol_mask_w, 2,
                             _hol_px, 7, COL_SOFT);
            } else {
                int total = 77 + _hol_px + 12;
                int off = (int)((nowms * 20UL / 1000UL) % (uint32_t)total);
                blitMaskSpan(gfx, RIGHT_X, BOTTOM_Y, fb, _hol_mask_w,
                             2 + off - 77, 77, 7, COL_SOFT);
            }
        }
    }
}
