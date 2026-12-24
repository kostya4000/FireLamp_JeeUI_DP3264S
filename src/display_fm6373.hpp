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
#include "display_frame_clock.hpp"
#include <soc/gpio_struct.h>
#include <LittleFS.h>
#include <cstdarg>
#include "gdma_lcd_parallel16.hpp"
#ifdef FM6373_FPS_DEBUG
#include <esp_timer.h>
#endif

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
        uint32_t pclk{3200000};          // LCD_CAM clock, Hz
        uint8_t  gain{255};              // FM6373 current gain cap (0..255)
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
    // Ring of DMA row buffers in internal RAM. 10 buffers give ~9 ms of
    // run-ahead at 3.2 MHz so CPU stalls during flash/NVS writes do not
    // corrupt the DMA timing stream.
    static constexpr int ROW_BUFS = 10;
    uint16_t *row_buf[ROW_BUFS] = {};

    static constexpr int SNAPS = 3;      // triple snapshot in internal RAM
    CRGB *snap = nullptr;

    // Fast generator tables: scan bits per 7168-clock period and 8-bit
    // colour value -> 8-clock S-PWM bit sequence. Hot tables live in internal
    // RAM (the engine object itself is allocated from PSRAM by new).
    static constexpr uint32_t SCAN_PERIOD = 7168;   // lcm(112, 128, 64 A-pulses)
    uint16_t *_scan_up = nullptr;        // with LAT (upload part of the frame)
    uint16_t *_scan_run = nullptr;       // free-run tail, no LAT
    uint16_t _bitseq8[256]{};            // 8-bit value -> reversed 8 bits
    uint16_t _mask8[8]{};                // RGB bits -> lane masks

    volatile int snap_idx = 0;           // buffer currently sent to the panel
    volatile int snap_ready_idx = 0;     // newest complete snapshot
    volatile int snap_write_idx = 0;     // buffer engine_show is filling
    volatile bool snap_ready = false;
    portMUX_TYPE snap_mux = portMUX_INITIALIZER_UNLOCKED;
    volatile size_t next_off = 0;
    volatile uint32_t _frames = 0;

    uint8_t _brt = 255;
    // Immediate panel blank flag. The DMA stream only changes when a new
    // snapshot is published by engine_show(); clear()/brightness(0) must also
    // reach the panel without waiting for another effect frame, otherwise a
    // stopped worker leaves the last frame frozen on non-multiplexed controllers.
    volatile bool _blank = false;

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

    static void IRAM_ATTR fill_cb(uint16_t *buf, void *arg) {
        auto *e = static_cast<FM6373_DisplayEngine *>(arg);
        const size_t off = e->next_off;
#ifdef FM6373_FPS_DEBUG
        static uint32_t fill_sum = 0, fill_max = 0, fill_n = 0;
        static uint32_t cyc_sum = 0, cyc_n = 0;
        const int64_t fill_t0 = esp_timer_get_time();
        const uint32_t cyc0 = (uint32_t)ESP.getCycleCount();
#endif

        if (off + ROW_WORDS >= (size_t)FRAME_CLOCKS) {
            // Frame boundary: publish the newest complete snapshot.  A
            // concurrent engine_show may be filling a third buffer; it never
            // touches snap_ready_idx, so the swap is never delayed/skipped.
            portENTER_CRITICAL(&e->snap_mux);
            if (e->snap_ready) {
                e->snap_idx = e->snap_ready_idx;
                e->snap_ready = false;
            }
            portEXIT_CRITICAL(&e->snap_mux);
            display_frame_clock_mark(esp_timer_get_time(),
                (int64_t)FRAME_CLOCKS * 1000000LL / (int64_t)e->_p.pclk);
            e->_frames++;
#ifdef FM6373_FPS_DEBUG
            {
                static uint32_t last_ms = 0, last_frames = 0;
                uint32_t now = millis();
                if (now - last_ms >= 5000) {
                    Serial0.printf("FM6373: pclk=%u Hz, fps=%u fill_avg=%u us fill_max=%u us cyc=%u\n",
                        (unsigned)e->_p.pclk,
                        (unsigned)((e->_frames - last_frames) * 1000 / (now - last_ms)),
                        fill_n ? (unsigned)(fill_sum / fill_n) : 0,
                        (unsigned)fill_max,
                        cyc_n ? (unsigned)(cyc_sum / cyc_n) : 0);
                    last_frames = e->_frames;
                    last_ms = now;
                    fill_sum = fill_max = fill_n = 0;
                    cyc_sum = cyc_n = 0;
                }
            }
#endif
        }

        uint32_t t = (uint32_t)off;
        int i = 0;

        {
            const CRGB *src = e->snap + (size_t)e->snap_idx * W * H;
            const bool blank = e->_blank;
            uint32_t sph = t % SCAN_PERIOD;
            bool up = t < UPLOAD_CLOCKS;

            while (i < ROW_WORDS) {
                const uint32_t bp = t & 15;
                const uint32_t avail_frame = FRAME_CLOCKS - t;
                const uint32_t avail_buf = (uint32_t)(ROW_WORDS - i);

                // Fast aligned 16-clock pixel block (8 data clocks + 8 blank).
                if (bp == 0 && avail_buf >= 16 && avail_frame >= 16 &&
                    sph <= SCAN_PERIOD - 16) {
                    if (t == UPLOAD_CLOCKS) up = false;
                    const uint32_t r = t >> 11;
                    const uint32_t p = t & 2047;
                    const uint16_t *sc = (up ? e->_scan_up : e->_scan_run) + sph;
                    if (r < H) {
                        const uint32_t x = (((p >> 4) & 7) << 4) + (p >> 7);
                        const CRGB c = blank ? CRGB(0, 0, 0) : src[(((r + 1) & (H - 1)) * W) + x];
                        uint32_t rs = e->_bitseq8[c.r];
                        uint32_t gs = e->_bitseq8[c.g];
                        uint32_t bs = e->_bitseq8[c.b];
                        uint16_t *o = buf + i;
                        for (int j = 0; j < 8; ++j) {
                            const uint32_t mi = (rs & 1) | ((gs & 1) << 1) | ((bs & 1) << 2);
                            o[j] = (uint16_t)(sc[j] | e->_mask8[mi]);
                            rs >>= 1; gs >>= 1; bs >>= 1;
                        }
                        memcpy(o + 8, sc + 8, 16);
                    } else {
                        memcpy(buf + i, sc, 32);
                    }
                    i += 16;
                    t += 16;
                    sph += 16;
                    if (sph == SCAN_PERIOD) sph = 0;
                    continue;
                }

                // General (partial / frame-boundary / buffer-end) block.
                uint32_t n = 16 - bp;
                if (n > avail_buf) n = avail_buf;
                if (n > avail_frame) n = avail_frame;

                const uint32_t r = t >> 11;
                const uint32_t p = t & 2047;
                const uint32_t ch = p >> 7;
                const uint32_t k = (p >> 4) & 7;
                uint32_t rs = 0, gs = 0, bs = 0;
                if (r < H) {
                    const CRGB c = blank ? CRGB(0, 0, 0) : src[(((r + 1) & (H - 1)) * W) + ((k << 4) + ch)];
                    rs = e->_bitseq8[c.r];
                    gs = e->_bitseq8[c.g];
                    bs = e->_bitseq8[c.b];
                }
                rs >>= bp; gs >>= bp; bs >>= bp;
                uint32_t nd = (bp < 8) ? (8 - bp) : 0;
                if (nd > n) nd = n;

                for (uint32_t j = 0; j < nd; ++j) {
                    const uint32_t mi = (rs & 1) | ((gs & 1) << 1) | ((bs & 1) << 2);
                    const uint16_t scan = up ? e->_scan_up[sph] : e->_scan_run[sph];
                    buf[i++] = (uint16_t)(scan | e->_mask8[mi]);
                    rs >>= 1; gs >>= 1; bs >>= 1;
                    if (++sph == SCAN_PERIOD) sph = 0;
                    if (++t == UPLOAD_CLOCKS) up = false;
                    if (t == FRAME_CLOCKS) { t = 0; sph = 0; up = true; }
                }
                for (uint32_t j = nd; j < n; ++j) {
                    const uint16_t scan = up ? e->_scan_up[sph] : e->_scan_run[sph];
                    buf[i++] = scan;
                    if (++sph == SCAN_PERIOD) sph = 0;
                    if (++t == UPLOAD_CLOCKS) up = false;
                    if (t == FRAME_CLOCKS) { t = 0; sph = 0; up = true; }
                }
            }
        }

#ifdef FM6373_FPS_DEBUG
        {
            const uint32_t us = (uint32_t)(esp_timer_get_time() - fill_t0);
            const uint32_t cyc = (uint32_t)ESP.getCycleCount() - cyc0;
            fill_sum += us;
            if (us > fill_max) fill_max = us;
            fill_n++;
            cyc_sum += cyc; cyc_n++;
        }
#endif

        e->next_off = off + ROW_WORDS;
        if (e->next_off >= (size_t)FRAME_CLOCKS) e->next_off -= (size_t)FRAME_CLOCKS;
    }

    void engine_show() override {
        const auto &src = (_active_buff || !backbuff) ? canvas->data() : backbuff->data();

        // Pick a buffer that is neither displayed nor pending ready.
        portENTER_CRITICAL(&snap_mux);
        int w = 0;
        while (w == snap_idx || (snap_ready && w == snap_ready_idx)) ++w;
        snap_write_idx = w;
        portEXIT_CRITICAL(&snap_mux);

        CRGB *dst = snap + (size_t)w * W * H;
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
        snap_ready_idx = snap_write_idx;
        snap_ready = true;
        _blank = false;          // a fresh frame always ends a blank state
        portEXIT_CRITICAL(&snap_mux);
    }

public:
    explicit FM6373_DisplayEngine(const Pins &pins) : _p(pins) {
#if defined(ARDUINO_HUIDU_HD_WF2) || defined(ARDUINO_HUIDU_HD_WF4) || defined(ARDUINO_HUIDU_HD_WFX)
        const uint32_t max_pclk = 3200000;
#else
        const uint32_t max_pclk = 4200000;
#endif
        if (_p.pclk < 400000)  _p.pclk = 400000;
        if (_p.pclk > max_pclk) _p.pclk = max_pclk;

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

        for (int i = 0; i < ROW_BUFS; ++i) {
            row_buf[i] = (uint16_t *)heap_caps_aligned_alloc(64, ROW_WORDS * 2,
                                                             MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
            if (!row_buf[i]) return;
        }

        // Snapshots are only read by the CPU row generator (not by DMA), so
        // keep them in PSRAM and leave internal RAM for the DMA ring.
        snap = (CRGB *)heap_caps_malloc(SNAPS * (size_t)W * H * sizeof(CRGB),
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!snap)
            snap = (CRGB *)heap_caps_malloc(SNAPS * (size_t)W * H * sizeof(CRGB),
                                            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        _scan_up = (uint16_t *)heap_caps_malloc(SCAN_PERIOD * sizeof(uint16_t),
                                                MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        _scan_run = (uint16_t *)heap_caps_malloc(SCAN_PERIOD * sizeof(uint16_t),
                                                 MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!snap || !_scan_up || !_scan_run) return;
        memset(snap, 0, SNAPS * (size_t)W * H * sizeof(CRGB));
        next_off = 0;

        // Build the fast generator tables. Colour is 8-bit; the old code
        // shifted it <<3 into the 11-bit S-PWM, so only 8 clocks per pixel
        // carry data and the remaining 8 are blank.
        for (int v = 0; v < 256; ++v) {
            uint16_t seq = 0;
            for (int j = 0; j < 8; ++j)
                if (v & (1 << (7 - j))) seq |= (uint16_t)(1u << j);
            _bitseq8[v] = seq;
        }
        _mask8[0] = 0;
        for (int m = 1; m < 8; ++m) {
            uint16_t x = 0;
            if (m & 1) x |= W_R0 | W_R1;
            if (m & 2) x |= W_G0 | W_G1;
            if (m & 4) x |= W_B0 | W_B1;
            _mask8[m] = x;
        }
        for (uint32_t tt = 0; tt < SCAN_PERIOD; ++tt) {
            const uint16_t w = scan_bits(tt, tt % 112);
            _scan_up[tt] = w;
            _scan_run[tt] = (uint16_t)(w & ~W_LAT);
        }
#ifdef FM6373_FPS_DEBUG
        Serial0.printf("DBG engine=%p scan=%p snap=%p CPU=%u MHz\n",
            (void*)this, (void*)_scan_up, (void*)snap, (unsigned)getCpuFrequencyMhz());
#endif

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
        bus.begin_row_engine(row_buf, ROW_BUFS, ROW_WORDS * 2, fill_cb, this);
    }

    const Pins &pins() const { return _p; }

    void clear() override {
        if (canvas) canvas->clear();
        if (backbuff) backbuff->clear();
        portENTER_CRITICAL(&snap_mux);
        _blank = true;
        portEXIT_CRITICAL(&snap_mux);
    }

    uint8_t brightness(uint8_t b) override {
        _brt = b;
        if (!b) _blank = true;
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
