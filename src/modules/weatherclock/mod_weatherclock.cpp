#include "mod_weatherclock.hpp"

#include <time.h>
#include <ArduinoJson.h>
#include <WiFi.h>

#include "log.h"
#include "../pixelclock/config/config.h"
#include "../pixelclock/clocks/clocks.h"
#include "../pixelclock/display/display.h"
#include "../pixelclock/weather/weather.h"

extern Settings settings;
extern bool wifiConnected;
extern bool ntpSynced;
void pixelclock_init_defaults();

WeatherClockModule::WeatherClockModule() : GenericModule(T_weatherclock, true) {
    pixelclock_init_defaults();
}

WeatherClockModule::~WeatherClockModule() {
    stop();
}

void WeatherClockModule::start() {
    if (_attached) return;
    std::lock_guard<std::mutex> lock(_mtx);
    _cb.id = (uint32_t)(uintptr_t)this;
    _cb.callback = [this](LedFB_GFX* gfx) { _draw(gfx); };
    _cb.layer = -1;   // full-screen weather layer: above equalizer, below overlays
    display.setSoloOverlay(_cb.id);   // weather screen shows alone: no other layers/effect
    display.attachOverlay(_cb);
    _attached = true;
    weatherClockSetActive(true);
    weatherSettingsChanged();
    LOGI(T_weatherclock, println, "weather clock overlay attached");
}

void WeatherClockModule::stop() {
    if (!_attached) return;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        display.detachOverlay(_cb.id);
        display.setSoloOverlay(0);
        _attached = false;
    }
    weatherClockSetActive(false);
    LOGI(T_weatherclock, println, "weather clock overlay detached");
}

void WeatherClockModule::load_cfg(JsonVariantConst cfg) {
    std::lock_guard<std::mutex> lock(_mtx);

    _use24h = cfg["use24h"] | _use24h;
    _hide_ampm = cfg["hide_ampm"] | _hide_ampm;

    int cb = cfg["colon_blink"] | _colon_blink;
    if (cb < 0 || cb > 2) cb = 1;
    _colon_blink = (uint8_t)cb;

    int cr = cfg["colon_rate"] | _colon_rate;
    if (cr < 1) cr = 1;
    if (cr > 50) cr = 50;
    _colon_rate = (uint8_t)cr;

    _weather_enabled = cfg["weather_enabled"] | _weather_enabled;
    _weather_use_fahrenheit = cfg["weather_use_fahrenheit"] | _weather_use_fahrenheit;
    int wl = cfg["weather_layout"] | _weather_layout;
    if (wl < 0 || wl > WEATHER_LAYOUT_MAX) wl = 0;
    _weather_layout = (uint8_t)wl;

    int ai = cfg["auto_interval"] | (int)_auto_interval;
    if (ai < 1) ai = 1;
    if (ai > 5) ai = 5;
    _auto_interval = (uint8_t)ai;
    int ad = cfg["auto_duration"] | (int)_auto_duration;
    if (ad < 0) ad = 0;
    if (ad > 60) ad = 60;
    _auto_duration = (uint8_t)ad;

    settings.use24Hour = _use24h;
    settings.hideAmPm = _hide_ampm;
    settings.colonBlinkMode = _colon_blink;
    settings.colonBlinkRate = _colon_rate;
    settings.weatherEnabled = _weather_enabled;
    settings.weatherUseFahrenheit = _weather_use_fahrenheit;
    settings.weatherLayout = _weather_layout;

    weatherSettingsChanged();
}

void WeatherClockModule::generate_cfg(JsonVariant cfg) const {
    cfg["use24h"] = _use24h;
    cfg["hide_ampm"] = _hide_ampm;
    cfg["colon_blink"] = _colon_blink;
    cfg["colon_rate"] = _colon_rate;
    cfg["weather_enabled"] = _weather_enabled;
    cfg["weather_use_fahrenheit"] = _weather_use_fahrenheit;
    cfg["weather_layout"] = _weather_layout;
    cfg["auto_interval"] = _auto_interval;
    cfg["auto_duration"] = _auto_duration;
}

void WeatherClockModule::_draw(LedFB_GFX* gfx) {
    if (!gfx) return;

    std::lock_guard<std::mutex> lock(_mtx);

    time_t now = time(nullptr);
    ntpSynced = (now >= 1700000000);
    wifiConnected = (WiFi.status() == WL_CONNECTED);

    settings.clockStyle = 14;
    settings.use24Hour = _use24h;
    settings.hideAmPm = _hide_ampm;
    settings.colonBlinkMode = _colon_blink;
    settings.colonBlinkRate = _colon_rate;
    settings.weatherEnabled = _weather_enabled;
    settings.weatherUseFahrenheit = _weather_use_fahrenheit;
    settings.weatherLayout = _weather_layout;

    // If the equalizer is below us, render into an offscreen frame and
    // composite non-black pixels so the equalizer stays visible behind.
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
    displayClockWithWeather();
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
