/*
 * DP3264S 128x64 — continuous DMA backend (ring of frame descriptors).
 *
 * Driver 8 sends one frame per DMA transfer and stops/restarts LCD_CAM at
 * every frame boundary.  That gap shows up as random bright stripes, a rare
 * horizontal shift and an occasional picture drop.
 *
 * This backend keeps LCD_CAM/GDMA running forever: several complete DP3264S
 * streams live in PSRAM, the descriptors form a circle, and a builder task
 * rewrites the slot that the DMA has already passed.  The panel never stops
 * between frames.
 */
#pragma once

#include <memory>
#include <mutex>
#include <algorithm>
#include <cstring>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#include <esp_cache.h>

#include "ledfb_esp32.hpp"
#include "dp3264s_dma_bus.h"
#include "dp3264s_stream.h"

class DP3264S_Ring_DisplayEngine : public DisplayEngine<CRGB> {
    static constexpr int W = 128, H = 64;
    static constexpr int SLOTS = 4;
    static constexpr size_t SLOT_WORDS = 200000;   // one frame needs 197300

    DP3264S_DMA_Bus bus;
    uint16_t *slots = nullptr;                     // SLOTS * SLOT_WORDS in PSRAM
    size_t frame_bytes = 0;

    uint16_t user[W * H] = {};
    uint16_t frame[W * H] = {};
    uint16_t build_frame[W * H] = {};
    std::mutex frame_mtx;
    volatile uint32_t frame_seq = 0;
    volatile uint32_t built_seq = 0;

    uint8_t cfg_index = 0;
    uint8_t _brt = 255;
    TaskHandle_t builder = nullptr;
    bool _ready = false;

    static void builderTask(void *arg) {
        auto *e = static_cast<DP3264S_Ring_DisplayEngine *>(arg);
        for (;;) {
            if (!e->_ready) {
                vTaskDelay(pdMS_TO_TICKS(100));
                continue;
            }
            const uint32_t seq = e->frame_seq;
            if (seq == e->built_seq) {
                vTaskDelay(1);
                continue;
            }

            e->frame_mtx.lock();
            memcpy(e->build_frame, e->frame, sizeof(e->frame));
            e->frame_mtx.unlock();

            // The DMA is in slot frameIndex(); build two slots ahead so it
            // cannot reach the slot while we are writing it.
            const int target = (int)((e->bus.frameIndex() + 2) % SLOTS);
            uint16_t *dst = e->slots + (size_t)target * SLOT_WORDS;
            const size_t n = dp3264s_build_stream(e->build_frame, dst,
                                                 SLOT_WORDS, e->cfg_index);
            if (n) {
                esp_cache_msync(dst, (n * 2 + 63u) & ~63u,
                                ESP_CACHE_MSYNC_FLAG_DIR_C2M);
                e->built_seq = seq;
            }
        }
    }

    void engine_show() override {
        auto &src = (_active_buff || !backbuff) ? canvas->data() : backbuff->data();
        const size_t n = std::min(src.size(), (size_t)(W * H));
        for (size_t i = 0; i < n; ++i) {
            const CRGB &c = src[i];
            const uint8_t r = (uint8_t)((uint16_t)c.r * _brt / 255);
            const uint8_t g = (uint8_t)((uint16_t)c.g * _brt / 255);
            const uint8_t b = (uint8_t)((uint16_t)c.b * _brt / 255);
            user[i] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
        }
        frame_mtx.lock();
        memcpy(frame, user, sizeof(frame));
        ++frame_seq;
        frame_mtx.unlock();
    }

public:
    bool _active_buff{true};
    std::shared_ptr<PixelDataBuffer<CRGB>> canvas;
    std::shared_ptr<PixelDataBuffer<CRGB>> backbuff;

    DP3264S_Ring_DisplayEngine() {
        canvas = std::make_shared<PixelDataBuffer<CRGB>>((size_t)W * H);

        slots = (uint16_t *)heap_caps_aligned_alloc(
            64, SLOTS * SLOT_WORDS * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        if (!slots) return;
        memset(slots, 0, SLOTS * SLOT_WORDS * sizeof(uint16_t));

        // Pre-build black frames into every slot; the DMA starts immediately.
        memset(build_frame, 0, sizeof(build_frame));
        for (int i = 0; i < SLOTS; ++i) {
            uint16_t *dst = slots + (size_t)i * SLOT_WORDS;
            const size_t n = dp3264s_build_stream(build_frame, dst, SLOT_WORDS,
                                                  cfg_index);
            if (!n) return;
            frame_bytes = n * 2;
            esp_cache_msync(dst, (n * 2 + 63u) & ~63u,
                            ESP_CACHE_MSYNC_FLAG_DIR_C2M);
        }

        DP3264S_DMA_Bus::Config cfg;
        cfg.pclk_hz = 5000000;
        if (bus.begin(cfg) != ESP_OK) return;
        if (bus.start_loop(slots, SLOT_WORDS * sizeof(uint16_t), frame_bytes,
                           SLOTS) != ESP_OK) return;

        _ready = true;
        if (xTaskCreatePinnedToCore(builderTask, "dp3264s_ring", 4096, this, 1,
                                    &builder, 0) != pdPASS)
            _ready = false;
    }

    ~DP3264S_Ring_DisplayEngine() {
        _ready = false;
        vTaskDelay(pdMS_TO_TICKS(50));
        if (builder) { vTaskDelete(builder); builder = nullptr; }
        bus.end();
        if (slots) { heap_caps_free(slots); slots = nullptr; }
    }

    bool ready() const { return _ready; }

    void clear() override {
        if (canvas) canvas->clear();
        if (backbuff) backbuff->clear();
        memset(user, 0, sizeof(user));
        frame_mtx.lock();
        memcpy(frame, user, sizeof(frame));
        ++frame_seq;
        frame_mtx.unlock();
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
