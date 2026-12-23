#pragma once

#include <memory>
#include <mutex>
#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "canvas/Arduino_Canvas_Mono.h"
#include "flipclock_draw.hpp"

// Модуль «Перекидные часы / Flip Clock» — полноэкранный оверлей в стиле
// flipclock.online: карточки с цифрами и анимацией перелистывания.
// Настройки: показывать секунды или только ЧЧ:ММ, 12/24-часовой формат,
// цвета цифр/карточек/фона, дата с настройками как у часов «Тетрис».
class FlipClockModule : public GenericModule {
    bool _show_seconds{false};
    bool _use24h{true};
    bool _blink_colon{true};
    uint8_t _scale{0};              // 0 = auto fit, 1..8 = digit pixel scale
    int16_t _pos_x{0}, _pos_y{0};   // clock position offset from center
    uint16_t _color_txt{0xFFFF};
    uint16_t _color_card{0x2104};
    uint16_t _color_bg{0x0000};     // hinge line color; background stays transparent

    // дата (те же поля и шрифты, что в модуле «Часы Тетрис»)
    bool _date_on{true};
    uint8_t _date_style{0};   // 0=цифрами, 1=текстом, 2=свой формат
    char _date_fmt[32]{"%d.%m.%Y"};
    uint8_t _date_font{0};
    uint16_t _date_color{0xFFFF};
    int16_t _date_x{0}, _date_y{52};
    int16_t _date_xoff{0}, _date_yoff{0};
    uint8_t _date_w{128}, _date_h{8}, _date_alpha{128};
    bool _date_mon_full{true};
    std::unique_ptr<Arduino_Canvas_Mono> _date_mask;

    std::mutex _mtx;
    overlay_cb_t _cb{};
    bool _attached{false};
    flipdraw::ClockState _st;

    void _draw(LedFB_GFX *gfx);

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    FlipClockModule();
    ~FlipClockModule() override;
    void start() override;
    void stop() override;
};
