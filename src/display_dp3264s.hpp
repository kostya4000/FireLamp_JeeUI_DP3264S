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
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "ledfb_esp32.hpp"
#include "ESP32_DP3264S.h"
#include "EmbUI.h"
#ifndef DP3264S_DMA_BRIGHTNESS
#define DP3264S_DMA_BRIGHTNESS 200   // 0..255, DMA path only
#endif

#ifdef DP3264S_USE_DMA
#include <esp_heap_caps.h>
#include <esp_cache.h>
#include "dma/lcd_gdma_parallel16.hpp"
#include "dma/dp3264s_stream.hpp"
#endif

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
#ifdef DP3264S_USE_DMA
            s = (uint16_t)s * DP3264S_DMA_BRIGHTNESS / 255;
#endif
            _lut[v] = (uint8_t)((uint16_t)s * 15 * 16 / 255);  // 0..240
        }
        _lut_brt = _brt;
    }

    std::mutex _mtx;                     // защищает frame[]
    uint16_t frame[W * H]{};             // общий RGB565-кадр
    TaskHandle_t _task{nullptr};

#ifdef DP3264S_USE_DMA
    DpDmaBus16 _dma;
    uint16_t* _dma_ring{nullptr};
    uint8_t _cfg_index{0};
    static constexpr size_t DMA_MAX_WORDS = 140000;
    static constexpr size_t DMA_RING_SLOTS = 2;
    // 0 free, 1 building, 2 ready, 3 sending
    volatile uint8_t _dma_state[DMA_RING_SLOTS] = {0};
    size_t _dma_words[DMA_RING_SLOTS] = {0};
    std::mutex _dma_mtx;
    TaskHandle_t _builder_task{nullptr};
    bool _dma_ready{false};

    uint16_t *slot_buf(size_t i) {
        return _dma_ring + i * (DMA_MAX_WORDS * 2);
    }

    // DMA reads PSRAM directly; push dirty CPU cache lines out first.
    static void flush_slot(const void *p, size_t bytes) {
        esp_cache_msync(const_cast<void *>(p), (bytes + 63u) & ~63u,
                        ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    }

    // Готовит следующий кадр в свободный слот, пока другой отправляется.
    static void dmaBuilderTask(void *arg) {
        auto *e = static_cast<DP3264S_DisplayEngine *>(arg);
        for (;;) {
            int idx = -1;
            {
                std::lock_guard<std::mutex> lock(e->_dma_mtx);
                for (int i = 0; i < (int)DMA_RING_SLOTS; ++i)
                    if (e->_dma_state[i] == 0) { e->_dma_state[i] = 1; idx = i; break; }
            }
            if (idx < 0) { vTaskDelay(1); continue; }

            e->_mtx.lock();
            const size_t n = dp3264s_build_stream(e->frame, e->slot_buf(idx),
                                                  DMA_MAX_WORDS * 2, e->_cfg_index);
            e->_mtx.unlock();
            if (n) flush_slot(e->slot_buf(idx), n * 2);

            {
                std::lock_guard<std::mutex> lock(e->_dma_mtx);
                e->_dma_words[idx] = n;
                e->_dma_state[idx] = n ? 2 : 0;
            }
        }
    }
#endif

    static void refreshTask(void *arg) {
        auto *e = static_cast<DP3264S_DisplayEngine *>(arg);
#ifdef DP3264S_USE_DMA
        if (e->_dma_ready) {
            Serial0.begin(115200);
            uint32_t frames = 0, t0 = millis();
            for (;;) {
                int idx = -1;
                size_t words = 0;
                {
                    std::lock_guard<std::mutex> lock(e->_dma_mtx);
                    for (int i = 0; i < (int)DMA_RING_SLOTS; ++i)
                        if (e->_dma_state[i] == 2) {
                            e->_dma_state[i] = 3;
                            idx = i;
                            words = e->_dma_words[i];
                            break;
                        }
                }
                if (idx < 0) { vTaskDelay(1); continue; }

                const esp_err_t ret = e->_dma.send_stuff_once(e->slot_buf(idx),
                                                              words * 2);
                if (ret != ESP_OK)
                    Serial0.printf("DMA: send err %d\n", (int)ret);

                {
                    std::lock_guard<std::mutex> lock(e->_dma_mtx);
                    e->_dma_state[idx] = 0;
                }

                if ((++frames & 31) == 0) {
                    const uint32_t dt = millis() - t0;
                    Serial0.printf("DMA: %u frames / %u ms pclk=%u\n",
                                   (unsigned)frames, (unsigned)dt,
                                   (unsigned)e->_dma.pclk_hz());
                    frames = 0;
                    t0 = millis();
                }
            }
        }
        Serial0.begin(115200);
        Serial0.println("DMA: not ready -> bit-bang fallback");
#endif
        for (;;) {
            e->_mtx.lock();
            memcpy(e->panel.getBuffer(), e->frame, sizeof(e->frame));
            e->_mtx.unlock();
            e->panel.show();
            vTaskDelay(1);               // обязательно: idle/UI должны успевать работать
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

#ifdef DP3264S_USE_DMA
        _dma_ring = (uint16_t*)heap_caps_aligned_alloc(
            64, DMA_RING_SLOTS * DMA_MAX_WORDS * 2 * sizeof(uint16_t),
            MALLOC_CAP_SPIRAM);
        if (_dma_ring) {
            DpDmaBus16::config_t cfg{};
            cfg.pin_wr = 17;              // LCD PCLK, not connected to panel
            cfg.invert_pclk = false;
            cfg.pin_data[0] = 4;
            cfg.pin_data[1] = 5;
            cfg.pin_data[2] = 6;
            cfg.pin_data[3] = 7;
            cfg.pin_data[4] = 8;
            cfg.pin_data[5] = 9;
            cfg.pin_data[6] = 11;         // LAT
            cfg.pin_data[7] = 12;         // OE/ROW
            cfg.pin_data[8] = 13;
            cfg.pin_data[9] = 14;
            cfg.pin_data[10] = 15;
            cfg.pin_data[11] = 16;
            cfg.pin_data[12] = 10;        // CLK as data bit
            for (int i = 13; i < 16; ++i) cfg.pin_data[i] = -1;
            _dma.config(cfg);
            _dma_ready = (_dma.setup_lcd_dma_periph() == ESP_OK);
        }

        if (_dma_ready)
            xTaskCreatePinnedToCore(dmaBuilderTask, "dmaBuild", 3072, this, 1,
                                    &_builder_task, 0);
#endif

        // отправитель на PRO_CPU (ядро 0), эффекты — на APP_CPU
        xTaskCreatePinnedToCore(refreshTask, "dp3264s", 4096, this, 2, &_task, 0);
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
