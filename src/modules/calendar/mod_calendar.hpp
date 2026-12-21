#pragma once

#include <memory>
#include <mutex>
#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "canvas/Arduino_Canvas_Mono.h"

// Модуль «Календарь»: слева большие часы, дата под ними, погода
// (OpenWeather из «Сервиса погоды»), справа календарь месяца с заголовком,
// днями недели и строкой дня/праздника под календарём. Нижняя левая область
// (y>=50) оставлена свободной под оверлей MQTT-датчиков.
class CalendarModule : public GenericModule, public Task {
    bool _use24h{true};
    bool _blink_colon{true};
    bool _holiday_auto{true};
    String _holiday_manual;
    int16_t _date_pos_x{0};
    int16_t _date_pos_y{23};

    std::mutex _mtx;
    overlay_cb_t _cb{};
    bool _attached{false};

    // cached text masks
    std::unique_ptr<Arduino_Canvas_Mono> _date_mask;   // "Вт, 16 дек" (50x8)
    int _date_key{-1};
    std::unique_ptr<Arduino_Canvas_Mono> _title_mask;  // "Декабрь 2026" (77x8)
    int _title_key{-1};
    int _title_px{0};
    std::unique_ptr<Arduino_Canvas_Mono> _hdr_mask;    // weekday labels (77x8)
    int _hdr_key{-1};
    std::unique_ptr<Arduino_Canvas_Mono> _hol_mask;    // bottom ticker (dyn x7)
    String _hol_drawn;
    int _hol_px{0};
    int _hol_mask_w{0};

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
    void _ensure_holiday_mask(const String& text);
    void _draw_weather(LedFB_GFX* gfx) const;

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    CalendarModule();
    ~CalendarModule() override;
    void start() override;
    void stop() override;
};
