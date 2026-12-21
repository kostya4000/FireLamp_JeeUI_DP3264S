#pragma once
#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "tetrisclock_draw.hpp"
#include <memory>
#include "canvas/Arduino_Canvas_Mono.h"

// Часы "Тетрис": время собирается из падающих фигурок.
// Модуль рисует поверх эффекта через overlay-callback на каждом кадре.
class TetrisClockModule : public GenericModule {
    TetrisClock::State _state{};
    int16_t _x{0}, _y{0};
    uint8_t _scale{0};      // 0 = авто
    uint8_t _speed{5};      // 1..10
    bool _attached{false};
    overlay_cb_t _cb{};

    // дата (как в профиле «Часы поверх эффекта»)
    bool _date_on{false};
    uint8_t _date_style{0};   // 0=цифрами, 1=текстом, 2=свой формат
    char _date_fmt[32]{"%d.%m.%Y"};
    uint8_t _date_font{0};
    uint16_t _date_color{0xFFFF};
    int16_t _date_x{0}, _date_y{52};
    int16_t _date_xoff{0}, _date_yoff{0};   // text cursor offset inside the date mask
    uint8_t _date_w{128}, _date_h{8}, _date_alpha{128};
    bool _date_mon_full{true};
    std::unique_ptr<Arduino_Canvas_Mono> _date_mask;

    void _draw(LedFB_GFX *gfx);

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    TetrisClockModule();
    ~TetrisClockModule() override;
    void start() override;
    void stop() override;
};
