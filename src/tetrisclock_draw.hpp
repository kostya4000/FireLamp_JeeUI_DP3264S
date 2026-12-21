#pragma once
#include <stdint.h>
#include <time.h>
#include "ledfb.hpp"

// Общий рендерер часов «Тетрис»: время собирается из падающих фигурок.
// Используется модулем TetrisClockModule (оверлей) и эффектом EffectTetrisClock.
namespace TetrisClock {

struct State {
    uint8_t digits[4]{};
    uint8_t block[4]{};
    uint8_t fall[4]{};
    uint32_t next_step{0};
    bool started{false};
};

// Обновить состояние анимации по текущему времени (localtime) и millis().
// speed: 1..10 (скорость падения фигурок).
void update(State& st, const struct tm& t, uint32_t now_ms, uint8_t speed);

// Отрисовать часы на LedFB_GFX (оверлей модуля).
// off_x/off_y — смещение, scale == 0 — авто-масштаб под размер экрана.
void draw_gfx(LedFB_GFX* gfx, const State& st, const struct tm& t,
              int16_t off_x = 0, int16_t off_y = 0, uint8_t scale = 0, uint8_t scale_y = 0);

// Отрисовать часы непосредственно в CRGB-канвас эффекта.
void draw_fb(LedFB<CRGB>* fb, const State& st, const struct tm& t,
             int16_t off_x = 0, int16_t off_y = 0, uint8_t scale = 0, uint8_t scale_y = 0);

} // namespace TetrisClock
