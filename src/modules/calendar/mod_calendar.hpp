#pragma once

#include <mutex>
#include "modules/mod_manager.hpp"
#include "display.hpp"

// Модуль «Календарь»: информационное табло 128×64.
// Слева — крупные часы, строка даты и погода (OpenWeather из «Сервиса
// погоды»), нижняя левая область (y>=51) свободна для датчиков MQTT.
// Справа — календарь месяца с заголовком, днями недели, красными
// выходными/праздниками, синей рамкой сегодняшнего дня и строкой
// праздника/дня внизу. Вся графика рисуется компактным пиксельным
// шрифтом 3×5 (см. calendar_font.hpp), без U8g2-канвасов.
class CalendarModule : public GenericModule, public Task {
    bool _use24h{true};
    bool _blink_colon{true};
    bool _holiday_auto{true};
    String _holiday_manual;
    int16_t _date_pos_x{0};
    int16_t _date_pos_y{25};

    std::mutex _mtx;
    overlay_cb_t _cb{};
    bool _attached{false};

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
