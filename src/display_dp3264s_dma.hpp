/*
 * DP3264S 128x64 backend on LCD_CAM + GDMA.
 *
 * The bit-bang backend is CPU-timed and is occasionally preempted by Wi-Fi,
 * which shows up as flicker/gaps.  This backend builds the DP3264S LCD stream
 * in PSRAM and lets GDMA clock it out; the panel timing no longer depends on
 * the CPU being on time.
 *
 * Library: lib/ESP32_DP3264S_DMA (from kostya4000/ESP32-DP3264S).
 */
#pragma once

#include <memory>
#include <mutex>
#include <algorithm>
#include <cstring>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "ledfb_esp32.hpp"
#include "DP3264S_DMA.h"

class DP3264S_DMA_DisplayEngine : public DisplayEngine<CRGB> {
    static constexpr int W = 128, H = 64;

    DP3264S_DMA panel;
    bool _active_buff{true};
    std::shared_ptr<PixelDataBuffer<CRGB>> canvas;
    std::shared_ptr<PixelDataBuffer<CRGB>> backbuff;
    uint8_t _brt{255};

    std::mutex _mtx;

    void engine_show() override {
        auto &src = (_active_buff || !backbuff) ? canvas->data() : backbuff->data();
        uint16_t *dst = panel.buffer();
        const size_t n = std::min(src.size(), (size_t)(W * H));
        for (size_t i = 0; i < n; ++i) {
            const CRGB &c = src[i];
            dst[i] = (uint16_t)(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3));
        }
        panel.show();
    }

public:
    explicit DP3264S_DMA_DisplayEngine(const DP3264S_DMA_Pins &pins = DP3264S_DMA_Pins()) {
        canvas = std::make_shared<PixelDataBuffer<CRGB>>((size_t)W * H);
        // Keep the DMA worker tasks away from core 0 (Wi-Fi/PHY). Network
        // activity was preempting the sender and causing the 3-second gap.
        if (panel.begin(pins, 5000000, 1)) {
            panel.setBrightness(255);
        }
    }

    ~DP3264S_DMA_DisplayEngine() {
        panel.end();
    }

    bool ready() const { return panel.ready(); }

    void clear() override {
        if (canvas) canvas->clear();
        if (backbuff) backbuff->clear();
        std::lock_guard<std::mutex> lock(_mtx);
        memset(panel.buffer(), 0, (size_t)W * H * sizeof(uint16_t));
        panel.show();
    }

    uint8_t brightness(uint8_t b) override {
        _brt = b;
        panel.setBrightness(b);
        return b;
    }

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
