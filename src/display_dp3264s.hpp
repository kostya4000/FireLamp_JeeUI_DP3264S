/*
 * DP3264S 128x64 backend for FireLamp_JeeUI / LedFB.
 *
 * CRGB canvas -> RGB565 -> ESP32_DP3264S.
 * Панель обновляется отдельной задачей на другом ядре, поэтому мерцание
 * не зависит от времени расчёта эффекта: эффект может считаться дольше
 * кадра, а панель всё равно рефрешится непрерывно.
 */
#pragma once

#include <memory>
#include <mutex>
#include <algorithm>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "ledfb_esp32.hpp"
#include "ESP32_DP3264S.h"

class DP3264S_DisplayEngine : public DisplayEngine<CRGB> {
    static constexpr int W = 128, H = 64;

    ESP32_DP3264S panel;                 // GFXcanvas16 + bit-bang driver
    bool _active_buff{true};
    std::shared_ptr<PixelDataBuffer<CRGB>> canvas;
    std::shared_ptr<PixelDataBuffer<CRGB>> backbuff;
    uint8_t _brt{255};
    uint8_t _lut[256]{};                 // 8-bit -> 4-bit с запасом под дизеринг
    uint8_t _lut_brt{0};

    static const uint8_t *bayer() {
        static const uint8_t b[16] = {0,8,2,10, 12,4,14,6, 3,11,1,9, 15,7,13,5};
        return b;
    }

    void updateLut() {
        if (_lut_brt == _brt) return;
        for (int v = 0; v < 256; ++v) {
            uint16_t s = (uint16_t)v * _brt / 255;      // масштаб яркости
            _lut[v] = (uint8_t)((uint16_t)s * 15 * 16 / 255);  // 0..240
        }
        _lut_brt = _brt;
    }

    std::mutex _mtx;                     // защищает frame[]
    uint16_t frame[W * H]{};             // общий RGB565-кадр
    TaskHandle_t _task{nullptr};

    static void refreshTask(void *arg) {
        auto *e = static_cast<DP3264S_DisplayEngine *>(arg);
        for (;;) {
            e->_mtx.lock();
            memcpy(e->panel.getBuffer(), e->frame, sizeof(e->frame));
            e->_mtx.unlock();
            e->panel.show();
            vTaskDelay(1);               // обязательно: иначе idle/WiFi голодают и UI виснет
        }
    }

    void engine_show() override {
        auto &src = (_active_buff || !backbuff) ? canvas->data() : backbuff->data();
        const size_t n = std::min(src.size(), (size_t)(W * H));
        updateLut();
        const uint8_t *b = bayer();
        _mtx.lock();
        for (size_t i = 0; i < n; ++i) {
            uint8_t d = b[((i / W) & 3) * 4 + ((i % W) & 3)];
            uint8_t r4 = (uint8_t)((_lut[src[i].r] + d) >> 4);
            uint8_t g4 = (uint8_t)((_lut[src[i].g] + d) >> 4);
            uint8_t b4 = (uint8_t)((_lut[src[i].b] + d) >> 4);
            // нижний порог: ненулевой пиксель не пропадает на малой яркости
            if (src[i].r && !r4) r4 = 1;
            if (src[i].g && !g4) g4 = 1;
            if (src[i].b && !b4) b4 = 1;
            frame[i] = (uint16_t)((r4 << 12) | (g4 << 7) | (b4 << 1));
        }
        _mtx.unlock();
    }

public:
    DP3264S_DisplayEngine(uint16_t w = W, uint16_t h = H) {
        (void)w; (void)h;
        canvas = std::make_shared<PixelDataBuffer<CRGB>>((size_t)W * H);
        panel.begin();
        panel.fillScreen(0);
        panel.show();

        // отдельная задача рефреша на PRO_CPU (ядро 0), эффекты живут на APP_CPU
        xTaskCreatePinnedToCore(refreshTask, "dp3264s", 2048, this, 2, &_task, 0);
    }

    void clear() override {
        if (canvas) canvas->clear();
        if (backbuff) backbuff->clear();
        _mtx.lock();
        memset(frame, 0, sizeof(frame));
        _mtx.unlock();
    }

    uint8_t brightness(uint8_t b) override { _brt = b; return b; }

    void doubleBuffer(bool active) override {
        if (active && !backbuff) {
            backbuff = std::make_shared<PixelDataBuffer<CRGB>>(canvas->size());
            return;
        }
        if (!active && backbuff) {
            backbuff.reset();
            _active_buff = true;
        }
    }

    bool doubleBuffer() const override { return (bool)backbuff; }

    void flipBuffer() override { if (backbuff) canvas->swap(*backbuff); }

    bool toggleBuffer() override {
        if (backbuff) _active_buff = !_active_buff;
        return _active_buff;
    }

    std::shared_ptr<PixelDataBuffer<CRGB>> getBuffer() override { return canvas; }
    std::shared_ptr<PixelDataBuffer<CRGB>> getBackBuffer() override { return backbuff ? backbuff : canvas; }
    std::shared_ptr<PixelDataBuffer<CRGB>> getActiveBuffer() override {
        return (_active_buff || !backbuff) ? canvas : backbuff;
    }

    void copyBack2Front() override { if (backbuff) *canvas = *backbuff; }
    void copyFront2Back() override { if (backbuff) *backbuff = *canvas; }
};
