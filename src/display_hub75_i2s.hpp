#pragma once

#include <algorithm>
#include "ledfb_esp32.hpp"

#ifdef LEDFB_WITH_HUB75_I2S

// Local replacement for LedFB's ESP32HUB75_DisplayEngine. The upstream
// implementation allocates mx_height * mx_height pixels instead of
// mx_width * mx_height, which truncates common non-square panels.
class LegacyHUB75I2SDisplayEngine final : public DisplayEngine<CRGB> {
    MatrixPanel_I2S_DMA panel;
    std::shared_ptr<PixelDataBuffer<CRGB>> canvas;
    std::shared_ptr<PixelDataBuffer<CRGB>> backbuff;
    uint16_t width;
    uint16_t height;
    bool active_front{true};
    bool initialized{false};

    void engine_show() override {
        const auto &src = (active_front || !backbuff) ? canvas : backbuff;
        if (!src) return;

        const size_t count = std::min(src->size(), (size_t)width * height);
        for (size_t i = 0; i < count; ++i) {
            panel.drawPixelRGB888(i % width, i / width,
                                  (*src)[i].r, (*src)[i].g, (*src)[i].b);
        }
        // With DMA double buffering enabled, pixel writes go to the back
        // buffer; publish the completed frame atomically with a flip. Without
        // it the DMA scans a buffer that is being modified pixel-by-pixel and
        // the panel visibly flickers/blinks.
        panel.flipDMABuffer();
    }

public:
    explicit LegacyHUB75I2SDisplayEngine(const HUB75_I2S_CFG &cfg)
        : panel(cfg), width(cfg.mx_width), height(cfg.mx_height) {
        canvas = std::make_shared<PixelDataBuffer<CRGB>>(
            (size_t)width * height);
        initialized = panel.begin();
    }

    bool ready() const { return initialized; }

    void clear() override {
        if (canvas) canvas->clear();
        if (backbuff) backbuff->clear();
        panel.clearScreen();
        panel.flipDMABuffer();   // show blank immediately in double-buffer mode
    }

    uint8_t brightness(uint8_t value) override {
        panel.setBrightness(value);
        return value;
    }

    void doubleBuffer(bool enabled) override {
        if (enabled && !backbuff) {
            backbuff = std::make_shared<PixelDataBuffer<CRGB>>(
                (size_t)width * height);
        } else if (!enabled && backbuff) {
            backbuff.reset();
            active_front = true;
        }
    }

    bool doubleBuffer() const override {
        return static_cast<bool>(backbuff);
    }

    void flipBuffer() override {
        if (backbuff) canvas->swap(*backbuff);
    }

    bool toggleBuffer() override {
        if (backbuff) active_front = !active_front;
        return active_front;
    }

    std::shared_ptr<PixelDataBuffer<CRGB>> getBuffer() override {
        return canvas;
    }

    std::shared_ptr<PixelDataBuffer<CRGB>> getBackBuffer() override {
        return backbuff ? backbuff : canvas;
    }

    std::shared_ptr<PixelDataBuffer<CRGB>> getActiveBuffer() override {
        return (active_front || !backbuff) ? canvas : backbuff;
    }

    void copyBack2Front() override {
        if (backbuff) *canvas = *backbuff;
    }

    void copyFront2Back() override {
        if (backbuff) *backbuff = *canvas;
    }
};

#endif  // LEDFB_WITH_HUB75_I2S
