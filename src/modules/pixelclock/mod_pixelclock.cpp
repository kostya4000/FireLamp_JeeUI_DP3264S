#include "mod_pixelclock.hpp"

#include <time.h>
#include <ArduinoJson.h>
#include <WiFi.h>

#include "log.h"
#include "pixelclock_render.h"
#include "config/config.h"
#include "clocks/clock_globals.h"
#include "display/display.h"
#include "weather/weather.h"

// Integration globals defined in pixelclock_globals.cpp
extern Settings settings;
extern bool wifiConnected;
extern bool ntpSynced;
extern uint8_t cycleActiveStyle;
void pixelclock_init_defaults();

// Time-digit + colon color accessor used by the ported renderers is defined
// in clocks/clock_common.cpp (digitColor()).

PixelClockModule::PixelClockModule() : GenericModule(T_pixelclock, true) {
    pixelclock_init_defaults();
}

PixelClockModule::~PixelClockModule() {
    stop();
}

void PixelClockModule::start() {
    if (_attached) return;
    std::lock_guard<std::mutex> lock(_mtx);
    _cb.id = (uint32_t)(uintptr_t)this;
    _cb.callback = [this](LedFB_GFX* gfx) { _draw(gfx); };
    _cb.layer = -1;   // full-screen style: render above equalizer, below foreground overlays
    display.attachOverlay(_cb);
    _attached = true;
    _reset_requested = true;
    LOGI(T_pixelclock, println, "pixel clock overlay attached");
}

void PixelClockModule::stop() {
    if (!_attached) return;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        display.detachOverlay(_cb.id);
        _attached = false;
    }
    LOGI(T_pixelclock, println, "pixel clock overlay detached");
}

void PixelClockModule::load_cfg(JsonVariantConst cfg) {
    std::lock_guard<std::mutex> lock(_mtx);

    int style = cfg["style"] | _style;
    if (style < 0 || style > 17) style = 0;
    _style = (uint8_t)style;

    _use24h = cfg["use24h"] | _use24h;
    _hide_ampm = cfg["hide_ampm"] | _hide_ampm;

    int df = cfg["date_format"] | _date_format;
    if (df < 0 || df > 3) df = 0;
    _date_format = (uint8_t)df;

    int cb = cfg["colon_blink"] | _colon_blink;
    if (cb < 0 || cb > 2) cb = 1;
    _colon_blink = (uint8_t)cb;

    int cr = cfg["colon_rate"] | _colon_rate;
    if (cr < 1) cr = 1;
    if (cr > 50) cr = 50;
    _colon_rate = (uint8_t)cr;

    _show_date = cfg["show_date"] | _show_date;

    int ds = cfg["date_style"] | _date_style;
    if (ds < 0 || ds > 2) ds = 0;
    _date_style = (uint8_t)ds;

    int dl = cfg["date_lang"] | _date_lang;
    if (dl < 0 || dl > 2) dl = 0;
    _date_lang = (uint8_t)dl;

    _date_mon_full = cfg["date_mon"] | _date_mon_full;
    _date_color = cfg["date_color"] | _date_color;
    _date_x = cfg["date_x"] | (int)_date_x;
    _date_y = cfg["date_y"] | (int)_date_y;

    int wf = cfg["weekday_fmt"] | _weekday_fmt;
    if (wf < 0 || wf > 2) wf = 0;
    _weekday_fmt = (uint8_t)wf;
    _weekday_x = cfg["weekday_x"] | (int)_weekday_x;
    _weekday_y = cfg["weekday_y"] | (int)_weekday_y;
    _clock_x = cfg["clock_x"] | (int)_clock_x;
    _clock_y = cfg["clock_y"] | (int)_clock_y;
    _cycle_clk_dx = cfg["cycle_clk_dx"] | (int)_cycle_clk_dx;
    _cycle_clk_dy = cfg["cycle_clk_dy"] | (int)_cycle_clk_dy;
    int cs = cfg["cycle_seconds"] | (int)_cycle_seconds;
    if (cs < 5) cs = 5;
    if (cs > 3600) cs = 3600;
    _cycle_seconds = (uint16_t)cs;

    _weather_enabled = cfg["weather_enabled"] | _weather_enabled;
    _weather_use_fahrenheit = cfg["weather_use_fahrenheit"] | _weather_use_fahrenheit;
    int wl = cfg["weather_layout"] | _weather_layout;
    if (wl < 0 || wl > WEATHER_LAYOUT_MAX) wl = 0;
    _weather_layout = (uint8_t)wl;

    settings.clockStyle = _style;
    settings.use24Hour = _use24h;
    settings.hideAmPm = _hide_ampm;
    settings.dateFormat = _date_format;
    settings.dateShow = _show_date;
    settings.dateStyle = _date_style;
    settings.dateLang = _date_lang;
    settings.dateMonFull = _date_mon_full;
    settings.dateX = _date_x;
    settings.dateY = _date_y;
    settings.weekdayFmt = _weekday_fmt;
    settings.weekdayX = _weekday_x;
    settings.weekdayY = _weekday_y;
    settings.clockX = _clock_x;
    settings.clockY = _clock_y;
    settings.cycleClkDx = _cycle_clk_dx;
    settings.cycleClkDy = _cycle_clk_dy;
    settings.cycleSeconds = _cycle_seconds;
    settings.weatherEnabled = _weather_enabled;
    settings.weatherUseFahrenheit = _weather_use_fahrenheit;
    settings.weatherLayout = _weather_layout;
    settings.spriteColors[COL_DATE] = _date_color;
    settings.colonBlinkMode = _colon_blink;
    settings.colonBlinkRate = _colon_rate;

    // Optional date-row setting shared by styles that support it.
    settings.snakeShowDate = _show_date;
    settings.tetrisShowDate = _show_date;
    settings.asteroidsShowDate = _show_date;
    settings.dinoShowDate = _show_date;
    settings.matrixShowDate = _show_date;
    settings.doomShowDate = _show_date;

    weatherSettingsChanged();
    _reset_requested = true;
}

void PixelClockModule::generate_cfg(JsonVariant cfg) const {
    cfg["style"] = _style;
    cfg["use24h"] = _use24h;
    cfg["hide_ampm"] = _hide_ampm;
    cfg["date_format"] = _date_format;
    cfg["colon_blink"] = _colon_blink;
    cfg["colon_rate"] = _colon_rate;
    cfg["show_date"] = _show_date;
    cfg["date_style"] = _date_style;
    cfg["date_lang"] = _date_lang;
    cfg["date_mon"] = _date_mon_full ? 1 : 0;
    cfg["date_color"] = _date_color;
    cfg["date_x"] = _date_x;
    cfg["date_y"] = _date_y;
    cfg["weekday_fmt"] = _weekday_fmt;
    cfg["weekday_x"] = _weekday_x;
    cfg["weekday_y"] = _weekday_y;
    cfg["clock_x"] = _clock_x;
    cfg["clock_y"] = _clock_y;
    cfg["cycle_clk_dx"] = _cycle_clk_dx;
    cfg["cycle_clk_dy"] = _cycle_clk_dy;
    cfg["cycle_seconds"] = _cycle_seconds;
    cfg["weather_enabled"] = _weather_enabled;
    cfg["weather_use_fahrenheit"] = _weather_use_fahrenheit;
    cfg["weather_layout"] = _weather_layout;
}

void PixelClockModule::_draw(LedFB_GFX* gfx) {
    if (!gfx) return;

    std::unique_lock<std::mutex> lock(_mtx, std::defer_lock);
    if (!lock.try_lock()) return;

    if (_reset_requested) {
        _reset_requested = false;
        pixelclock_reset_state();
    }

    time_t now = time(nullptr);
    ntpSynced = (now >= 1700000000);
    wifiConnected = (WiFi.status() == WL_CONNECTED);

    settings.clockStyle = _style;
    settings.use24Hour = _use24h;
    settings.hideAmPm = _hide_ampm;
    settings.dateFormat = _date_format;
    settings.dateShow = _show_date;
    settings.dateStyle = _date_style;
    settings.dateLang = _date_lang;
    settings.dateMonFull = _date_mon_full;
    settings.dateX = _date_x;
    settings.dateY = _date_y;
    settings.weekdayFmt = _weekday_fmt;
    settings.weekdayX = _weekday_x;
    settings.weekdayY = _weekday_y;
    settings.clockX = _clock_x;
    settings.clockY = _clock_y;
    settings.cycleClkDx = _cycle_clk_dx;
    settings.cycleClkDy = _cycle_clk_dy;
    settings.cycleSeconds = _cycle_seconds;
    settings.weatherEnabled = _weather_enabled;
    settings.weatherUseFahrenheit = _weather_use_fahrenheit;
    settings.weatherLayout = _weather_layout;
    settings.spriteColors[COL_DATE] = _date_color;
    settings.colonBlinkMode = _colon_blink;
    settings.colonBlinkRate = _colon_rate;

    // If a lower overlay layer exists (equalizer), render into an offscreen
    // RGB565 frame first and composite only non-black clock pixels over it, so
    // the equalizer stays visible behind the clock instead of being erased.
    const bool transparent = display.hasOverlayBelow(_cb.layer);
    LedFB_GFX* target = gfx;
    if (transparent) {
        const int w = gfx->width(), h = gfx->height();
        if (!_off_fb || _off_fb->w() != w || _off_fb->h() != h) {
            _off_fb = std::make_shared<LedFB<uint16_t>>((uint16_t)w, (uint16_t)h);
            _off_gfx = std::make_shared<LedFB_GFX>(_off_fb);
        }
        target = _off_gfx.get();
    }

    pc_display.setOffset(0, 0);
    pc_display.setTarget(target);
    pc_display.clearDisplay();
    if (_style == 9)
        pc_display.setOffset(_cycle_clk_dx, _cycle_clk_dy);
    pixelclock_render(_style);
    pc_display.setOffset(0, 0);
    pc_display.setTarget(nullptr);

    if (transparent) {
        const int w = gfx->width(), h = gfx->height();
        for (int y = 0; y < h; ++y) {
            const size_t row = (size_t)y * (size_t)w;
            for (int x = 0; x < w; ++x) {
                const uint16_t c = _off_fb->at(row + (size_t)x);
                if (c) gfx->writePixelPreclipped((int16_t)x, (int16_t)y, c);
            }
        }
    }
}
