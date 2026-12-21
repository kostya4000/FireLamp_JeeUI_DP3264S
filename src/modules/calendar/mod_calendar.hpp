#pragma once

#include <memory>
#include <mutex>
#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "canvas/Arduino_Canvas_Mono.h"

// Модуль «Календарь»: информационное табло 128×64.
// Слева — крупные часы, строка даты и погода (OpenWeather из «Сервиса
// погоды»), нижняя левая область (y>=51) свободна для датчиков MQTT.
// Справа — календарь месяца с заголовком, днями недели, красными
// выходными/праздниками, синей рамкой сегодняшнего дня и строкой
// праздника/дня внизу. По умолчанию вся графика рисуется компактным
// пиксельным шрифтом 3×5 (см. calendar_font.hpp); в настройках можно
// выбрать совместимый встроенный U8g2-шрифт для текстовых зон.
class CalendarModule : public GenericModule, public Task {
    bool _use24h{true};
    bool _blink_colon{true};
    bool _holiday_auto{true};
    String _holiday_manual;
    int16_t _date_pos_x{0};
    int16_t _date_pos_y{25};
    uint8_t _text_font{255};   // 255 = built-in pixel 3x5, else index in fonts[]

    std::mutex _mtx;
    overlay_cb_t _cb{};
    bool _attached{false};

    // lazy U8g2 text canvas used only for built-in fonts
    std::unique_ptr<Arduino_Canvas_Mono> _txt_mask;

    // fetched daily holiday from calend.ru RSS
    String _fetched_holiday;
    int _fetched_day{-1};

    // cached current weather from OpenWeather
    bool _w_valid{false};
    float _w_temp{0.0f}, _w_tmin{0.0f}, _w_tmax{0.0f};
    int _w_id{800};
    bool _w_night{false};
    uint32_t _w_last{0};       // last weather fetch attempt (epoch seconds)

    void _draw(LedFB_GFX* gfx);
    void _poll();
    String _fetch_holiday(const struct tm& t);
    bool _fetch_weather();

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    CalendarModule();
    ~CalendarModule() override;
    void start() override;
    void stop() override;
};
