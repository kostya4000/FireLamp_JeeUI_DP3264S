#pragma once

#include <memory>
#include <mutex>

#include "modules/mod_manager.hpp"
#include "display.hpp"

// Модуль «Погода / Weather clock» — погодный экран из AnimatedPixelClock
// (Keralots, MIT): анимированный значок текущей погоды, температура,
// мин/макс, влажность, восход/закат и прогноз (OpenWeatherMap).
class WeatherClockModule : public GenericModule {
    bool _use24h{true};
    bool _hide_ampm{false};
    uint8_t _colon_blink{1};    // 0=always on, 1=blink, 2=always off
    uint8_t _colon_rate{10};    // tenths of Hz (10 = 1 Hz)
    bool _weather_enabled{true};
    bool _weather_use_fahrenheit{false};
    uint8_t _weather_layout{0}; // 0..WEATHER_LAYOUT_MAX
    uint8_t _auto_interval{3};  // periodic popup interval, minutes 1..10
    uint8_t _auto_duration{0};  // popup duration, seconds 0..60 (0 = disabled)

    std::mutex _mtx;
    overlay_cb_t _cb{};
    bool _attached{false};
    // Offscreen layer used when another overlay (equalizer) renders below the
    // weather screen; black pixels are treated as transparent.
    std::shared_ptr<LedFB<uint16_t>> _off_fb;
    std::shared_ptr<LedFB_GFX> _off_gfx;

    void _draw(LedFB_GFX* gfx);

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    WeatherClockModule();
    ~WeatherClockModule() override;
    void start() override;
    void stop() override;
};
