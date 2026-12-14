/*
 * FM6373 128x64 (1/64 scan, TC7559KB) backend for FireLamp_JeeUI.
 *
 * Working S-PWM path:
 *   - LCD_CAM + GDMA (FM6373Bus) streams the panel bus continuously.
 *   - The 143353-clock stream is generated per DMA buffer from a snapshot.
 *     The generator works in 16-clock pixel blocks (one pixel fetch per block)
 *     and keeps a phase counter, so it costs only a few cycles per clock and
 *     does not starve the effect worker.
 *   - 11-bit S-PWM greyscale, full 128-pixel row on both RGB lanes.
 *   - GPIOs come from the web UI HUB75 page; PCLK is configurable too.
 *   - engine_show() snapshots the canvas; the snapshot is swapped at the
 *     stream frame boundary (no tearing).
 *
 * PCLK must be derived from bus_freq in the LCD_CAM driver: the old 10 MHz
 * default made the 2-clock row-select pulses too short for the TC7559 shift
 * register and the image was stretched. 820 kHz is the safe reference;
 * higher values scale the frame rate.
 */
#pragma once

#include <memory>
#include <mutex>
#include <cstring>
#include <algorithm>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#include "ledfb_esp32.hpp"
#include <soc/gpio_struct.h>
#include <LittleFS.h>
#include <cstdarg>
#include "gdma_lcd_parallel16.hpp"

class FM6373_DisplayEngine : public DisplayEngine<CRGB> {
public:
    static constexpr int W = 128;
    static constexpr int H = 64;

    // Pin map + clock, edited in the WebUI (display.json -> hub75 object).
    struct Pins {
        int8_t r0{4}, g0{5}, b0{6};      // RGB1 lane (left half)
        int8_t r1{7}, g1{8}, b1{9};      // RGB2 lane (right half)
        int8_t clk{10}, lat{11}, oe{12};
        int8_t a{13}, b{14}, c{15};      // TC7559: A=LCK, B=BK, C=DIN
        uint32_t pclk{1600000};          // LCD_CAM clock, Hz
        uint8_t  gain{212};              // FM6373 current gain step (0..255)
    };

private:
    enum : uint16_t {
        W_R0 = 1u << 0, W_G0 = 1u << 1, W_B0 = 1u << 2,
        W_R1 = 1u << 3, W_G1 = 1u << 4, W_B1 = 1u << 5,
        W_LAT = 1u << 6, W_OE = 1u << 7,
        W_A = 1u << 8, W_B = 1u << 9, W_C = 1u << 10,
    };

    static constexpr int CHIPS = 8;
    // Two DMA descriptors per buffer (FM_DMA_MAX = 4092 bytes each).
    static constexpr int ROW_WORDS = 4092;

    // One reference frame: 64 rows x 2048 clocks + free-run tail.
    static constexpr uint32_t UPLOAD_CLOCKS = 64u * 2048u;   // 131072
    static constexpr uint32_t FRAME_CLOCKS  = 143353u;

    Pins _p;
    uint32_t _rgb_lo[64]{};
    uint32_t _rgb_hi[64]{};
    uint32_t _lanes_lo = 0;
    uint32_t _lanes_hi = 0;

    // FM6373 register profile: 64S DP32020B (register-config 1).
    static const uint16_t *regR() {
        static const uint16_t r[47] = {
            0x0000,0x0100,0x023f,0x033f,0x0402,0x0508,0x0602,0x0710,
            0x0810,0x0900,0x0a00,0x0b00,0x0c01,0x0d03,0x0e02,0x0f11,
            0x10c2,0x1121,0x1201,0x1300,0x1400,0x1500,0x1600,0x17f0,
            0x181f,0x1900,0x1a1f,0x1b10,0x1cbe,0x1d0e,0x1e42,0x1f24,
            0x2008,0x2101,0x221c,0x5400,0x5400,0x5400,0x5400,0x5400,
            0x5403,0x5403,0x5403,0x5403,0x5403,0x5403,0x2300};
        return r;
    }
    static const uint16_t *regG() {
        static const uint16_t r[47] = {
            0x0000,0x0100,0x023f,0x033f,0x0402,0x0508,0x0602,0x0710,
            0x0810,0x0900,0x0a00,0x0b00,0x0c08,0x0d03,0x0e04,0x0f11,
            0x10c2,0x1121,0x1201,0x1300,0x1400,0x1500,0x1600,0x17f0,
            0x181f,0x1950,0x1a1f,0x1b10,0x1cbe,0x1d0e,0x1e46,0x1f20,
            0x2008,0x2101,0x221c,0x5400,0x5400,0x5400,0x5400,0x5400,
            0x5403,0x5403,0x5403,0x5403,0x5403,0x5403,0x2300};
        return r;
    }
    static const uint16_t *regB() {
        static const uint16_t r[47] = {
            0x0000,0x0100,0x023f,0x033f,0x0402,0x0508,0x0602,0x0710,
            0x0810,0x0900,0x0a00,0x0b00,0x0c08,0x0d01,0x0e04,0x0f11,
            0x10c2,0x1121,0x1201,0x1300,0x1400,0x1500,0x1600,0x17f0,
            0x181f,0x1900,0x1a1f,0x1b10,0x1cbe,0x1d0e,0x1e48,0x1f20,
            0x2010,0x2101,0x221c,0x5400,0x5400,0x5400,0x5400,0x5400,
            0x5403,0x5403,0x5403,0x5403,0x5403,0x5403,0x2300};
        return r;
    }

    FM6373Bus bus;
    FM6373Bus::config_t _cfg{};
    uint16_t *row_buf[2] = {nullptr, nullptr};

    CRGB snap[2][W * H];
    volatile int snap_idx = 0;
    volatile bool snap_ready = false;
    volatile bool snap_writing = false;
    portMUX_TYPE snap_mux = portMUX_INITIALIZER_UNLOCKED;
    volatile size_t next_off = 0;
    volatile uint32_t _frames = 0;

    uint8_t _brt = 255;

    std::shared_ptr<PixelDataBuffer<CRGB>> canvas;
    std::shared_ptr<PixelDataBuffer<CRGB>> backbuff;
    bool _active_buff = true;

    // ---- runtime GPIO helpers (bit-bang register init) ----
    static inline void pin_set(int8_t p) {
        if (p < 0) return;
        if (p < 32) GPIO.out_w1ts = 1u << p;
        else        GPIO.out1_w1ts.val = 1u << (p - 32);
    }
    static inline void pin_clr(int8_t p) {
        if (p < 0) return;
        if (p < 32) GPIO.out_w1tc = 1u << p;
        else        GPIO.out1_w1tc.val = 1u << (p - 32);
    }

    void build_rgb_mask() {
        _lanes_lo = _lanes_hi = 0;
        const int8_t pins[6] = {_p.r0, _p.g0, _p.b0, _p.r1, _p.g1, _p.b1};
        for (int i = 0; i < 6; ++i) {
            if (pins[i] < 0) continue;
            if (pins[i] < 32) _lanes_lo |= 1u << pins[i];
            else              _lanes_hi |= 1u << (pins[i] - 32);
        }
        for (int v = 0; v < 64; ++v) {
            uint32_t lo = 0, hi = 0;
            for (int i = 0; i < 6; ++i) {
                if (!(v & (1 << i)) || pins[i] < 0) continue;
                if (pins[i] < 32) lo |= 1u << pins[i];
                else              hi |= 1u << (pins[i] - 32);
            }
            _rgb_lo[v] = lo;
            _rgb_hi[v] = hi;
        }
    }

    inline void set_rgb(uint8_t v) {
        const uint32_t lo = _rgb_lo[v & 0x3f];
        const uint32_t hi = _rgb_hi[v & 0x3f];
        GPIO.out_w1ts = lo;
        GPIO.out_w1tc = _lanes_lo & ~lo;
        GPIO.out1_w1ts.val = hi;
        GPIO.out1_w1tc.val = _lanes_hi & ~hi;
    }
    inline void pulse_clk() {
        pin_set(_p.clk);
        __asm__ volatile("nop;nop;nop;");
        pin_clr(_p.clk);
    }

    void send_clocks(uint16_t n) {
        set_rgb(0);
        while (n--) pulse_clk();
    }
    void send_latches(uint16_t n) {
        set_rgb(0);
        pin_set(_p.lat);
        while (n--) pulse_clk();
        pin_clr(_p.lat);
    }
    void send_vsync() {
        set_rgb(0);
        pulse_clk();
        send_latches(3);
    }
    void send_word_all(uint16_t data, uint8_t latches) {
        const int total = CHIPS * 16;
        set_rgb(0);
        pin_clr(_p.lat);
        for (int i = 0; i < total; ++i) {
            if (i == total - latches) pin_set(_p.lat);
            const uint8_t bit = (data >> (15 - (i & 15))) & 1;
            set_rgb(bit ? 0x3f : 0x00);
            pulse_clk();
        }
        pin_clr(_p.lat);
        set_rgb(0);
    }
    void send_word_rgb(uint16_t r, uint16_t g, uint16_t b, uint8_t latches) {
        const int total = CHIPS * 16;
        set_rgb(0);
        pin_clr(_p.lat);
        for (int i = 0; i < total; ++i) {
            if (i == total - latches) pin_set(_p.lat);
            const uint8_t bit = 15 - (i & 15);
            const uint8_t rb = (r >> bit) & 1;
            const uint8_t gb = (g >> bit) & 1;
            const uint8_t bb = (b >> bit) & 1;
            set_rgb(rb | (gb << 1) | (bb << 2) | (rb << 3) | (gb << 4) | (bb << 5));
            pulse_clk();
        }
        pin_clr(_p.lat);
        set_rgb(0);
    }
    // Replace the low byte of the current-gain register word (addr 0x1C).
    inline uint16_t with_gain(uint16_t w) const {
        return ((w & 0xFF00) == 0x1C00) ? (uint16_t)(0x1C00u | _p.gain) : w;
    }

    void send_config_word(uint8_t idx) {
        send_vsync();
        send_clocks(8);
        send_latches(11);
        send_clocks(8);
        send_latches(14);
        send_clocks(8);
        send_word_all(0x00aa, 5);
        send_word_all(0x01aa, 5);
        send_word_rgb(with_gain(regR()[idx]), with_gain(regG()[idx]), with_gain(regB()[idx]), 5);
        send_word_all(0x0055, 5);
        send_word_all(0x0155, 5);
        send_clocks(8);
    }

    // Scan timing (LAT/OE/A/C) of the reference frame for one clock.
    //   A  : 2 clocks, rising every 112 clocks (phase 91)
    //   C  : added on every 64th A pulse (row-register wrap)
    //   OE : 4 clocks at phase 100
    //   LAT: every 128 clocks, upload only (free-run latches no data)
    static inline uint16_t scan_bits(uint32_t t, uint32_t ph) {
        uint16_t w = 0;
        if (ph == 91 || ph == 92) {
            w |= W_A;
            if ((((t - 91) / 112) & 63) == 63) w |= W_C;
        }
        if (ph >= 100 && ph <= 103) w |= W_OE;
        if (t < UPLOAD_CLOCKS && (t & 127) == 127) w |= W_LAT;
        return w;
    }

    static void fill_cb(uint16_t *buf, void *arg) {
        auto *e = static_cast<FM6373_DisplayEngine *>(arg);
        const size_t off = e->next_off;

        if (off + ROW_WORDS >= (size_t)FRAME_CLOCKS) {
            // Frame boundary: publish the newest snapshot.
            portENTER_CRITICAL(&e->snap_mux);
            if (e->snap_ready && !e->snap_writing) {
                e->snap_idx = 1 - e->snap_idx;
                e->snap_ready = false;
            }
            portEXIT_CRITICAL(&e->snap_mux);
            e->_frames++;
#ifdef FM6373_FPS_DEBUG
            {
                static uint32_t last_ms = 0, last_frames = 0;
                uint32_t now = millis();
                if (now - last_ms >= 5000) {
                    Serial0.printf("FM6373: pclk=%u Hz, fps=%u\n",
                        (unsigned)e->_p.pclk,
                        (unsigned)((e->_frames - last_frames) * 1000 / (now - last_ms)));
                    last_frames = e->_frames;
                    last_ms = now;
                }
            }
#endif
        }

        const CRGB *src = e->snap[e->snap_idx];
        uint32_t t = (uint32_t)off;
        uint32_t ph = t % 112;
        int i = 0;
        while (i < ROW_WORDS) {
            const uint32_t r = t >> 11;
            const uint32_t p = t & 2047;
            const uint32_t ch = p >> 7;
            const uint32_t k = (p >> 4) & 7;
            const uint32_t bp = p & 15;

            uint32_t vr = 0, vg = 0, vb = 0;
            bool has_data = r < H;
            if (has_data) {
                // Full 128-pixel row on both lanes (8 chips x 16 channels).
                const uint32_t x = (k << 4) + ch;
                const CRGB c = src[((r + 1) & (H - 1)) * W + x];
                vr = (uint32_t)c.r << 3;
                vg = (uint32_t)c.g << 3;
                vb = (uint32_t)c.b << 3;
            }

            uint32_t n = 16 - bp;
            if (n > (uint32_t)(ROW_WORDS - i)) n = (uint32_t)(ROW_WORDS - i);

            for (uint32_t j = 0; j < n; ++j) {
                uint16_t w = scan_bits(t, ph);
                const int bit = 10 - (int)(bp + j);
                if (has_data && bit >= 0) {
                    if ((vr >> bit) & 1)  w |= W_R0 | W_R1;
                    if ((vg >> bit) & 1)  w |= W_G0 | W_G1;
                    if ((vb >> bit) & 1)  w |= W_B0 | W_B1;
                }
                buf[i++] = w;

                ++t;
                if (++ph == 112) ph = 0;
                if (t >= FRAME_CLOCKS) { t = 0; ph = 0; }
            }
        }

        e->next_off = off + ROW_WORDS;
        if (e->next_off >= (size_t)FRAME_CLOCKS) e->next_off -= (size_t)FRAME_CLOCKS;
    }

    void engine_show() override {
        const auto &src = (_active_buff || !backbuff) ? canvas->data() : backbuff->data();

        portENTER_CRITICAL(&snap_mux);
        snap_writing = true;
        const int w = 1 - snap_idx;
        portEXIT_CRITICAL(&snap_mux);

        CRGB *dst = snap[w];
        if (_brt == 255) {
            memcpy(dst, src.data(), sizeof(CRGB) * W * H);
        } else {
            for (size_t i = 0; i < (size_t)W * H; ++i) {
                dst[i].r = (uint8_t)((uint16_t)src[i].r * _brt / 255);
                dst[i].g = (uint8_t)((uint16_t)src[i].g * _brt / 255);
                dst[i].b = (uint8_t)((uint16_t)src[i].b * _brt / 255);
            }
        }

        portENTER_CRITICAL(&snap_mux);
        snap_ready = true;
        snap_writing = false;
        portEXIT_CRITICAL(&snap_mux);
    }

public:
    explicit FM6373_DisplayEngine(const Pins &pins) : _p(pins) {
        if (_p.pclk < 400000)  _p.pclk = 400000;
        if (_p.pclk > 5000000) _p.pclk = 5000000;

        canvas = std::make_shared<PixelDataBuffer<CRGB>>((size_t)W * H);
#ifdef FM6373_FPS_DEBUG
        Serial0.begin(115200);
#endif
        build_rgb_mask();

        pinMode(_p.oe, OUTPUT);
        digitalWrite(_p.oe, HIGH);
        const int all[] = {_p.r0, _p.g0, _p.b0, _p.r1, _p.g1, _p.b1,
                           _p.clk, _p.lat, _p.a, _p.b, _p.c};
        for (int q : all) if (q >= 0) { pinMode(q, OUTPUT); digitalWrite(q, LOW); }
        pin_set(_p.oe);
        delay(10);
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < 47; ++i) { send_config_word(i); delay(2); }

        // Seed the TC7559 row shift register with one token.
        pin_clr(_p.c);
        for (int i = 0; i < 64; ++i) {
            pin_set(_p.b);
            pin_set(_p.a);
            delayMicroseconds(2);
            pin_clr(_p.a);
            pin_clr(_p.b);
            delayMicroseconds(1);
        }

        for (int i = 0; i < 2; ++i)
            row_buf[i] = (uint16_t *)heap_caps_aligned_alloc(64, ROW_WORDS * 2,
                                                             MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        if (!row_buf[0] || !row_buf[1]) return;
        memset(snap, 0, sizeof(snap));
        next_off = 0;

        FM6373Bus::config_t cfg;
        cfg.bus_freq = _p.pclk;
        cfg.pin_wr = _p.clk;
        cfg.pin_rd = -1;
        cfg.pin_rs = -1;
        cfg.pin_data[0] = _p.r0;
        cfg.pin_data[1] = _p.g0;
        cfg.pin_data[2] = _p.b0;
        cfg.pin_data[3] = _p.r1;
        cfg.pin_data[4] = _p.g1;
        cfg.pin_data[5] = _p.b1;
        cfg.pin_data[6] = _p.lat;
        cfg.pin_data[7] = _p.oe;
        cfg.pin_data[8] = _p.a;
        cfg.pin_data[9] = _p.b;
        cfg.pin_data[10] = _p.c;
        for (int i = 11; i < 16; ++i) cfg.pin_data[i] = -1;
        cfg.invert_pclk = false;

        bus.config(cfg);
        if (!bus.init()) return;
        bus.begin_row_engine(row_buf[0], row_buf[1], ROW_WORDS * 2, fill_cb, this);
    }

    const Pins &pins() const { return _p; }

    void clear() override {
        if (canvas) canvas->clear();
        if (backbuff) backbuff->clear();
    }

    uint8_t brightness(uint8_t b) override {
        _brt = b;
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
