#pragma once

#include <memory>
#include <mutex>
#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "canvas/Arduino_Canvas_Mono.h"
#include "tetrisclock_draw.hpp"

// Модуль «Календарь»: слева часы (на выбор: перекидные Flip Clock,
// крупные цифровые или Тетрис), справа календарь текущего месяца с красными
// выходными/праздниками по производственному календарю calend.ru/work,
// снизу строка «сегодня за день» / праздник (авто с calend.ru RSS или свой
// текст).
class CalendarModule : public GenericModule, public Task {
    uint8_t _clock_type{0};      // 0=flip, 1=digital, 2=tetris
    bool _use24h{true};
    bool _blink_colon{true};
    bool _holiday_auto{true};
    String _holiday_manual;
    bool _swap_sides{false};     // calendar left, clock right
    bool _full_calendar{true};   // full-width calendar, time in top line
    int16_t _date_x{0};          // bottom date/holiday line position
    int16_t _date_y{56};

    std::mutex _mtx;
    overlay_cb_t _cb{};
    bool _attached{false};
    bool _reset{true};

    // mini flip-clock animation state (4 digits HH:MM)
    bool _anim{false};
    uint32_t _anim_start{0};
    uint8_t _fc_cur[4]{};
    uint8_t _fc_from[4]{};

    // tetris clock state
    TetrisClock::State _tet_state{};

    // cached text masks (5x8 U8g2 font)
    std::unique_ptr<Arduino_Canvas_Mono> _title_mask;
    std::unique_ptr<Arduino_Canvas_Mono> _hdr_mask;
    std::unique_ptr<Arduino_Canvas_Mono> _top_full_mask;
    std::unique_ptr<Arduino_Canvas_Mono> _hdr_full_mask;
    std::unique_ptr<Arduino_Canvas_Mono> _hol_mask;
    int _title_key{-1};
    int _hdr_key{-1};
    int _top_full_key{-1};
    int _hdr_full_key{-1};
    String _hol_drawn;
    int _hol_px{0};
    int _hol_mask_w{0};

    // fetched daily holiday from calend.ru RSS
    String _fetched_holiday;
    int _fetched_day{-1};

    void _draw(LedFB_GFX* gfx);
    void _poll();
    String _fetch_holiday(const struct tm& t);
    void _ensure_holiday_mask(const String& text);

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    CalendarModule();
    ~CalendarModule() override;
    void start() override;
    void stop() override;
};
