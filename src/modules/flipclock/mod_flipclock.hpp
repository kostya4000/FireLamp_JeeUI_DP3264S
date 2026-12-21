#pragma once

#include <mutex>
#include "modules/mod_manager.hpp"
#include "display.hpp"

// Модуль «Перекидные часы / Flip Clock» — полноэкранный оверлей в стиле
// flipclock.online: карточки с цифрами и анимацией перелистывания.
// Настройки: показывать секунды или только ЧЧ:ММ, 12/24-часовой формат,
// цвета цифр/карточек/фона.
class FlipClockModule : public GenericModule {
    bool _show_seconds{false};
    bool _use24h{true};
    uint16_t _color_txt{0xFFFF};
    uint16_t _color_card{0x2104};
    uint16_t _color_bg{0x0000};

    std::mutex _mtx;
    overlay_cb_t _cb{};
    bool _attached{false};
    bool _reset{true};
    bool _anim{false};
    uint32_t _anim_start{0};
    uint8_t _cur[6]{};
    uint8_t _from[6]{};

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
