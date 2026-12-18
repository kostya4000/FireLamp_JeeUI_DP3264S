#pragma once

#include <memory>
#include <mutex>

#include "modules/mod_manager.hpp"
#include "display.hpp"

// Модуль «Стили часов AnimatedPixelClock» — порт анимированных стилей
// (Mario, Space Invaders, Pong, Pac-Man, Snake, Tetris, Asteroids, Dino,
// Matrix Rain, Bomberman, TRON, Doom Fire и др.) как оверлея поверх эффекта.
class PixelClockModule : public GenericModule {
    uint8_t _style{0};
    bool _use24h{true};
    bool _hide_ampm{false};
    uint8_t _date_format{0};    // 0=DD/MM/YYYY, 1=MM/DD/YYYY, 2=YYYY-MM-DD, 3=DD.MM.YYYY
    uint8_t _colon_blink{1};    // 0=always on, 1=blink, 2=always off
    uint8_t _colon_rate{10};    // tenths of Hz (10 = 1 Hz)
    bool _show_date{true};      // for styles with optional date row
    uint8_t _date_style{0};     // 0=numeric, 1="DD month", 2="DD month YYYY"
    uint8_t _date_lang{0};      // 0=panel language, 1=RU, 2=EN
    bool _date_mon_full{true};  // full/short month name
    uint16_t _date_color{0xFFFF};
    int16_t _date_x{-1};        // -1 = per-style automatic position
    int16_t _date_y{-1};
    uint8_t _weekday_fmt{2};    // 0=off, 1=short, 2=full
    int16_t _weekday_x{-1};
    int16_t _weekday_y{-1};
    int16_t _clock_x{-1};       // Standard/Large clock position, -1 = auto
    int16_t _clock_y{-1};
    int16_t _cycle_clk_dx{0};   // Cycle All Styles scene shift
    int16_t _cycle_clk_dy{0};
    uint16_t _cycle_seconds{300}; // Cycle All Styles: seconds per style
    bool _weather_enabled{true};
    bool _weather_use_fahrenheit{false};
    uint8_t _weather_layout{0};

    std::mutex _mtx;
    overlay_cb_t _cb{};
    bool _attached{false};
    bool _reset_requested{false};
    // Offscreen layer used when another overlay (equalizer) renders below the
    // clock; black pixels of the rendered clock are treated as transparent.
    std::shared_ptr<LedFB<uint16_t>> _off_fb;
    std::shared_ptr<LedFB_GFX> _off_gfx;

    void _draw(LedFB_GFX* gfx);

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    PixelClockModule();
    ~PixelClockModule() override;
    void start() override;
    void stop() override;
};
