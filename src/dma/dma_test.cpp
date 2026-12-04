// Experimental DP3264S frame replay over LCD_CAM/GDMA.
// Not part of the normal firmware: enabled only with -DDP3264S_DMA_TEST.

#include "dma_test.hpp"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_cache.h>

#include "ESP32_DP3264S.h"
#include "dma/lcd_gdma_parallel16.hpp"
#include "dma/dp3264s_stream.hpp"

#ifdef DP3264S_DMA_DIAG
static void dma_diag_run() {
    ESP32_DP3264S panel;
    panel.begin();
    uint16_t* fb = panel.getBuffer();
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 128; ++x)
            fb[y * 128 + x] = (x < 64) ? 0xF800 : 0x001F;

    const size_t maxw = 140000;
    uint16_t* hi = (uint16_t*)heap_caps_malloc(maxw * 2, MALLOC_CAP_SPIRAM);
    uint16_t* lo = (uint16_t*)heap_caps_malloc(maxw * 2, MALLOC_CAP_SPIRAM);
    uint16_t* dir = (uint16_t*)heap_caps_malloc(maxw * 4, MALLOC_CAP_SPIRAM);
    Serial0.begin(115200); delay(300);
    if (!hi || !lo || !dir) { Serial0.println("diag: no mem"); return; }

    panel.startCapture(hi, lo, maxw);
    panel.show();
    size_t hn = panel.endCapture();
    size_t ln = panel.captureLowLength();
    uint8_t cfg = 0;
    size_t dn = dp3264s_build_stream(fb, dir, maxw * 2, cfg);
    Serial0.printf("DIAG hi=%u lo=%u direct=%u\n", (unsigned)hn, (unsigned)ln, (unsigned)dn);

    constexpr uint16_t CLK = 1u << 12;
    size_t n = std::min(hn, ln);
    size_t mism = 0, tail = 0, last_i = 0;
    size_t di[10] = {}; uint16_t da[10] = {}, db[10] = {}, dc[10] = {};
    for (size_t i = 0; i < n && i * 2 + 1 < dn; ++i) {
        uint16_t lowb = (i > 0) ? lo[i - 1] : lo[i];
        uint16_t e0 = (lowb & 0x00C0) | (hi[i] & 0x0F3F);
        uint16_t e1 = hi[i] | CLK;
        if (dir[i*2] != e0 || dir[i*2+1] != e1) {
            if (mism < 10) {
                di[mism] = i; da[mism] = dir[i*2]; db[mism] = dir[i*2+1];
                dc[mism] = e0;
            }
            ++mism;
            if (i >= 400) ++tail;
            last_i = i;
        }
    }
    Serial0.printf("DIAG mismatches=%u\n", (unsigned)mism);
    for (;;) {
        delay(1000);
        Serial0.printf("DIAGRES hi=%u lo=%u direct=%u mism=%u tail=%u last=%u\n",
                       (unsigned)hn, (unsigned)ln, (unsigned)dn, (unsigned)mism,
                       (unsigned)tail, (unsigned)last_i);
        const size_t k = mism < 10 ? mism : 10;
        for (size_t j = 0; j < k; ++j)
            Serial0.printf("  D j=%u i=%u dir=%04X/%04X exp=%04X\n",
                           (unsigned)j, (unsigned)di[j], da[j], db[j], dc[j]);
    }
}
#endif

void dma_test_run() {
#ifdef DP3264S_DMA_DIAG
    Serial.begin(115200);
    delay(1000);
    dma_diag_run();
#endif
    Serial.begin(115200);
    delay(1200);
    Serial.println("DP3264S DMA test: start");

    ESP32_DP3264S panel;
    panel.begin();   // bit-bang init: config registers + clear

    // simple static pattern: left red, right blue, white frame
    uint16_t* fb = panel.getBuffer();
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 128; ++x) {
            uint16_t c = (x < 64) ? 0xF800 : 0x001F;
            if (x == 0 || x == 127 || y == 0 || y == 63) c = 0xFFFF;
            fb[y * 128 + x] = c;
        }
    }

#ifdef DP3264S_DMA_DIRECT
    {
        const size_t maxw = 140000;
        uint16_t* ch = (uint16_t*)heap_caps_malloc(maxw * 2, MALLOC_CAP_SPIRAM);
        uint16_t* cl = (uint16_t*)heap_caps_malloc(maxw * 2, MALLOC_CAP_SPIRAM);
        uint16_t* dma = (uint16_t*)heap_caps_aligned_alloc(64, maxw * 4,
                                                            MALLOC_CAP_SPIRAM);
        if (!ch || !cl || !dma) return;

        panel.startCapture(ch, cl, maxw);
        panel.show();
        const size_t hn = panel.endCapture();
        const size_t ln = panel.captureLowLength();
        const size_t m = (hn < ln) ? hn : ln;
        constexpr uint16_t CLK = 1u << 12;
        const size_t words = m * 2;
        for (size_t i = 0; i < m; ++i) {
            const uint16_t lowb = (i > 0) ? cl[i - 1] : cl[i];
            dma[i * 2]     = (lowb & 0x00C0) | (ch[i] & 0x0F3F);
            dma[i * 2 + 1] = ch[i] | CLK;
        }

        DpDmaBus16 bus;
        DpDmaBus16::config_t cfg{};
        cfg.pin_wr = 17;
        cfg.invert_pclk = false;
        cfg.pin_data[0] = 4;
        cfg.pin_data[1] = 5;
        cfg.pin_data[2] = 6;
        cfg.pin_data[3] = 7;
        cfg.pin_data[4] = 8;
        cfg.pin_data[5] = 9;
        cfg.pin_data[6] = 11;
        cfg.pin_data[7] = 12;
        cfg.pin_data[8] = 13;
        cfg.pin_data[9] = 14;
        cfg.pin_data[10] = 15;
        cfg.pin_data[11] = 16;
        cfg.pin_data[12] = 10;
        for (int i = 13; i < 16; ++i) cfg.pin_data[i] = -1;
        bus.config(cfg);
        if (bus.setup_lcd_dma_periph() != ESP_OK) return;

        esp_cache_msync(dma, (words * 2 + 63u) & ~63u,
                        ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        const esp_err_t lr = bus.start_loop(dma, words * 2);
        Serial0.begin(115200);
        Serial0.printf("TOGGLE TEST words=%u ret=%d dma=%p\n",
                       (unsigned)words, (int)lr, (void*)dma);
        bool white = false;
        for (;;) {
            delay(3000);
            white = !white;
            for (size_t i = 0; i < words; ++i) {
                if (white) dma[i] |= 0x003F;
                else       dma[i] &= ~0x003F;
            }
            esp_cache_msync(dma, (words * 2 + 63u) & ~63u,
                            ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
            Serial0.printf("TOGGLE %d run=%d\n", white ? 1 : 0,
                           (int)LCD_CAM.lcd_user.lcd_start);
        }
    }
#endif

#ifdef DP3264S_DMA_TEST_BITBANG
    Serial.println("BITBANG reference pattern");
    for (;;) {
        panel.show();
        delay(1);
    }
#endif

    const size_t max_words = 140000;
    uint16_t* cap_high = (uint16_t*)heap_caps_malloc(max_words * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    uint16_t* cap_low  = (uint16_t*)heap_caps_malloc(max_words * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    if (!cap_high || !cap_low) {
        Serial.println("DMA test: no capture buffer");
        return;
    }

    panel.startCapture(cap_high, cap_low, max_words);
    panel.show();
    const size_t high_n = panel.endCapture();
    const size_t low_n = panel.captureLowLength();
    const size_t words = (high_n < low_n) ? high_n : low_n;
    Serial.printf("DMA test: captured %u high / %u low words\n", (unsigned)high_n, (unsigned)low_n);

    // Two LCD words per panel clock: data+CLK low, then data+CLK high.
    uint16_t* dma = (uint16_t*)heap_caps_malloc(140000 * 4, MALLOC_CAP_SPIRAM);
    if (!dma) {
        Serial.println("DMA test: no dma buffer");
        return;
    }
    constexpr uint16_t CLK_BIT = 1u << 12;
    for (size_t i = 0; i < words; ++i) {
        // LAT/OE from the real low state; RGB and row address A-D from the
        // high state, so the new row address is set before the clock edge.
        const uint16_t lowb = (i > 0) ? cap_low[i - 1] : cap_low[i];
        dma[i * 2]     = (lowb & 0x00C0) | (cap_high[i] & 0x0F3F);
        dma[i * 2 + 1] = cap_high[i] | CLK_BIT;    // CLK high, panel samples
    }

    DpDmaBus16 bus;
    DpDmaBus16::config_t cfg{};
    cfg.pin_wr = 17;            // LCD PCLK is not connected to the panel
    cfg.invert_pclk = false;
    cfg.pin_data[0] = 4;        // R0
    cfg.pin_data[1] = 5;        // G0
    cfg.pin_data[2] = 6;        // B0
    cfg.pin_data[3] = 7;        // R1
    cfg.pin_data[4] = 8;        // G1
    cfg.pin_data[5] = 9;        // B1
    cfg.pin_data[6] = 11;       // LAT
    cfg.pin_data[7] = 12;       // OE/ROW
    cfg.pin_data[8] = 13;       // A
    cfg.pin_data[9] = 14;       // B
    cfg.pin_data[10] = 15;      // C
    cfg.pin_data[11] = 16;      // D
    cfg.pin_data[12] = 10;      // CLK is a data bit now
    for (int i = 13; i < 16; ++i) cfg.pin_data[i] = -1;

    bus.config(cfg);
    esp_err_t err = bus.setup_lcd_dma_periph();
    if (err != ESP_OK) {
        Serial.printf("DMA test: init failed %d\n", (int)err);
        return;
    }

    Serial.println("DMA test: continuous loop");
    if (bus.start_loop(dma, words * 2 * 2) != ESP_OK) {
        Serial.println("DMA test: start_loop failed");
        return;
    }
    for (;;) {
        delay(1000);
    }
}
