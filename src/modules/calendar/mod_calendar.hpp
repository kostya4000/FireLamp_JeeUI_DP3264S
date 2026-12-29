#pragma once

#include <memory>
#include <mutex>
#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "canvas/Arduino_Canvas_Mono.h"

// Модуль «Календарь»: информационное табло 128×64, два режима.
// 0 — календарь месяца: слева часы, дата и погода (OpenWeather), справа
//     календарь с праздниками; y>=51 слева свободна под датчики MQTT.
// 1 — Lunar Clock: часы/дата, крупная фаза Луны (локальный расчёт),
//     процент освещённости, мини-фазы, восход/закат, длина дня и шкала
//     светового дня по координатам lat/lon.
// Текст рисуется компактным пиксельным шрифтом 3×5 (calendar_font.hpp)
// или встроенным U8g2 5×8 (text_font=0); в Lunar Clock шрифт применяется
// к дате, фазе/проценту, подписям, времени и длине дня.
class CalendarModule : public GenericModule, public Task {
    bool _use24h{true};
    bool _blink_colon{true};
    bool _holiday_auto{true};
    String _holiday_manual;
    int16_t _date_pos_x{0};
    int16_t _date_pos_y{25};
    uint8_t _text_font{255};   // 255 = built-in pixel 3x5, else index in fonts[]
    uint8_t _mode{0};          // 0 = month calendar, 1 = Lunar Clock
    uint8_t _lunar_scene{0};   // 0 = moon+clouds, 1 = sunrise, 2 = sunset, 3 = auto
    float _lat{55.75f};        // observer latitude for sun times
    float _lon{37.62f};        // observer longitude (east positive)
    uint8_t _auto_interval{3};  // periodic popup interval, minutes 1..10
    uint8_t _auto_duration{0};  // popup duration, seconds 0..60 (0 = disabled)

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
    volatile bool _fetch_busy{false};

    void _draw(LedFB_GFX* gfx);
    void _poll();
    void _fetchTask();
    static void _fetchTaskEntry(void* arg);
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
    void setMode(uint8_t mode);
};
