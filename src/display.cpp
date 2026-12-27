/*
    This file is a part of FireLamp_JeeUI project
    https://github.com/vortigont/FireLamp_JeeUI

    Copyright © 2023-2024 Emil Muratov (Vortigont)

    FireLamp_JeeUI is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    FireLamp_JeeUI is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with FireLamp_JeeUI.  If not, see <https://www.gnu.org/licenses/>.

  (Этот файл — часть FireLamp_JeeUI.

   FireLamp_JeeUI - свободная программа: вы можете перераспространять ее и/или
   изменять ее на условиях Стандартной общественной лицензии GNU в том виде,
   в каком она была опубликована Фондом свободного программного обеспечения;
   либо версии 3 лицензии, либо (по вашему выбору) любой более поздней
   версии.

   FireLamp_JeeUI распространяется в надежде, что она будет полезной,
   но БЕЗО ВСЯКИХ ГАРАНТИЙ; даже без неявной гарантии ТОВАРНОГО ВИДА
   или ПРИГОДНОСТИ ДЛЯ ОПРЕДЕЛЕННЫХ ЦЕЛЕЙ. Подробнее см. в Стандартной
   общественной лицензии GNU.

   Вы должны были получить копию Стандартной общественной лицензии GNU
   вместе с этой программой. Если это не так, см.
   <https://www.gnu.org/licenses/>.)
*/

/*

An object file for LED output devices, backends and buffers
*/

#include <esp_timer.h>
#include "display.hpp"
#include "display_frame_clock.hpp"
#include "devices.h"
#include "embuifs.hpp"
#include "char_const.h"
#include <sdkconfig.h>
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#include "display_dp3264s_dma.hpp"
#include "display_dp3264s_ring.hpp"
#include "display_fm6373.hpp"
#include "display_fm6373_bb.hpp"
#endif
#include "display_hub75_i2s.hpp"
#include "log.h"

#define FASTLED_VOLTAGE         5
#define FASTLED_MIN_CURRENT     1000
#define DEFAULT_I2S_CLOCK_RATE  8000000

portMUX_TYPE g_frame_clk_mux = portMUX_INITIALIZER_UNLOCKED;
int64_t g_frame_last_us = 0;
int64_t g_frame_period_us = 0;
uint32_t g_frame_seq = 0;

void IRAM_ATTR display_frame_clock_mark(int64_t now_us, int64_t period_us) {
    portENTER_CRITICAL(&g_frame_clk_mux);
    if (!now_us) {
        g_frame_last_us = 0;
        g_frame_period_us = 0;
        g_frame_seq = 0;
    } else {
        if (g_frame_last_us > 0) {
            int64_t dt = now_us - g_frame_last_us;
            if (dt > 1000 && dt < 500000) g_frame_period_us = dt;
        }
        if (!g_frame_period_us) g_frame_period_us = period_us;
        g_frame_last_us = now_us;
        ++g_frame_seq;
    }
    portEXIT_CRITICAL(&g_frame_clk_mux);
}

int64_t display_next_frame_time_us() {
    int64_t last, period;
    portENTER_CRITICAL(&g_frame_clk_mux);
    last = g_frame_last_us;
    period = g_frame_period_us;
    portEXIT_CRITICAL(&g_frame_clk_mux);
    if (!last || !period) return 0;
    int64_t now = esp_timer_get_time();
    int64_t next = last + period;
    if (next <= now && period > 0) {
        int64_t k = (now - last) / period + 1;
        next = last + k * period;
    }
    return next;
}

int64_t display_frame_period_us() {
    int64_t period;
    portENTER_CRITICAL(&g_frame_clk_mux);
    period = g_frame_period_us;
    portEXIT_CRITICAL(&g_frame_clk_mux);
    return period;
}

uint32_t display_frame_counter() {
    uint32_t seq;
    portENTER_CRITICAL(&g_frame_clk_mux);
    seq = g_frame_seq;
    portEXIT_CRITICAL(&g_frame_clk_mux);
    return seq;
}

namespace {

// Read a HUB75 pin from display.json. Missing or -1 values fall back to the
// default wiring, so old configs keep working while WebUI values are honored.
int8_t hub75_pin(const JsonVariantConst &v, int8_t def) {
    int x = v | (int)def;
    return (x < 0) ? def : (int8_t)x;
}

// Reject out-of-range, duplicate or internally used pins (e.g. the LCD PCLK
// line on GPIO17) before the driver starts and locks up the panel bus.
bool hub75_pins_valid(const int8_t *pins, size_t n, int8_t internal_pin,
                      int max_pin = 48) {
    for (size_t i = 0; i < n; ++i) {
        if (pins[i] < 0 || pins[i] > max_pin) return false;
        if (internal_pin >= 0 && pins[i] == internal_pin) return false;
        for (size_t j = 0; j < i; ++j)
            if (pins[i] == pins[j]) return false;
    }
    return true;
}

// FM6373 PCLK limit. On Huidu HD-WF2/WF4 (no/slower external memory) PCLK
// above 3.2 MHz starves the row refill task and hangs the board; the S3
// development board with octal PSRAM is stable up to 4.2 MHz. Keep a safe
// compile-time ceiling so a saved config cannot brick the controller on boot.
uint32_t fm6373_max_pclk() {
#if defined(ARDUINO_HUIDU_HD_WF2) || defined(ARDUINO_HUIDU_HD_WF4) || defined(ARDUINO_HUIDU_HD_WFX)
    return 3200000;
#else
    return 4200000;
#endif
}

// Read the HUB75 pin map + FM6373 clock from display.json.
void hub75_read_pins(const JsonDocument &doc, Hub75Pins &p) {
    const JsonVariantConst h = doc[T_hub75];
    if (h.isNull()) return;
    p.r1 = hub75_pin(h[T_R1], p.r1);
    p.g1 = hub75_pin(h[T_G1], p.g1);
    p.b1 = hub75_pin(h[T_B1], p.b1);
    p.r2 = hub75_pin(h[T_R2], p.r2);
    p.g2 = hub75_pin(h[T_G2], p.g2);
    p.b2 = hub75_pin(h[T_B2], p.b2);
    p.a  = hub75_pin(h[T_A],  p.a);
    p.b  = hub75_pin(h[T_B],  p.b);
    p.c  = hub75_pin(h[T_C],  p.c);
    p.d  = hub75_pin(h[T_D],  p.d);
    p.e  = (int8_t)(h[T_E] | -1);
    p.clk = hub75_pin(h[T_CLK], p.clk);
    p.oe  = hub75_pin(h[T_OE],  p.oe);
    p.lat = hub75_pin(h[T_LAT], p.lat);
    p.fmclk = (uint32_t)(h[T_fmclk] | 3200) * 1000;
    const uint32_t max_pclk = fm6373_max_pclk();
    if (p.fmclk < 500000)  p.fmclk = 500000;
    if (p.fmclk > max_pclk) {
        LOGW(T_Display, printf, "FM6373 PCLK %u Hz exceeds safe limit %u Hz, clamping\n",
             (unsigned)p.fmclk, (unsigned)max_pclk);
        p.fmclk = max_pclk;
    }
    p.fmgain = (uint8_t)(h[T_fmgain] | 255);
}

#if defined(CONFIG_IDF_TARGET_ESP32S3)
DP3264S_DMA_Pins dp3264s_pins(const Hub75Pins &p) {
    DP3264S_DMA_Pins d;
    d.r0 = p.r1; d.g0 = p.g1; d.b0 = p.b1;
    d.r1 = p.r2; d.g1 = p.g2; d.b1 = p.b2;
    d.a = p.a; d.b = p.b; d.c = p.c; d.d = p.d;
    d.clk = p.clk; d.lat = p.lat; d.oe = p.oe;
    d.pclk = 17;   // LCD_CAM PCLK, not wired to the panel and not in the UI
    return d;
}
#endif

} // namespace

bool LEDDisplay::start(){
    display_frame_clock_mark(0, 0);
    if (_dengine) return true;   // Overlay engine already running
    LOGI("Display", println, "Starting display");

#if defined(FM6373_DEFAULT_DRIVER) && defined(CONFIG_IDF_TARGET_ESP32S3)
    // Dedicated FM6373 build: driver is fixed, pins/clock still come from
    // the WebUI display.json.
    {
        JsonDocument doc;
        Hub75Pins p;
        // deserializeFile() returns a DeserializationError: true means error.
        if (embuifs::deserializeFile(doc, TCONST_fcfg_display))
            return _start_fm6373(p);
        hub75_read_pins(doc, p);
        return _start_fm6373(p);
    }
#endif

    JsonDocument doc;
    if (embuifs::deserializeFile(doc, TCONST_fcfg_display)) {
#if defined(CONFIG_IDF_TARGET_ESP32S3)
        // если конфиг отсутствует — запускаем нашу панель DP3264S 128x64 на DMA
        return _start_dp3264s_dma(Hub75Pins{});
#else
        LOGE(T_Display, println, "display.json is missing; configure display in WebUI");
        return false;
#endif
    }

    // Явный dtype имеет приоритет: после переключения типа дисплея в конфиге
    // могут оставаться оба объекта (hub75 и ws2812).
    if (doc[T_display_type].is<int>()) {
        if (doc[T_display_type].as<int>() == static_cast<int>(engine_t::hub75))
            return _start_hub75(doc);
        return _start_rmt(doc);
    }

    // Старые конфиги без dtype определяем по наличию объекта hub75.
    if (doc[T_hub75].is<JsonObject>())
        return _start_hub75(doc);

    return _start_rmt(doc);
}

bool LEDDisplay::_start_rmt(const JsonDocument& doc){
    if (_dengine) return true;  // RMT already running

    LOGI(T_Display, println, "starting RMT engine");

    // shortcut
    JsonVariantConst o = doc[T_ws2812];

    if (o == nullptr) return false;    // no object with stripe config

    // load gpio value, if defined
    int gpio = o[T_mx_gpio] | -1;
    setGPIO(gpio);

    setColorOrder(o[T_col_order]);

    // set current, if defined
    setCurrentLimit(o[T_CLmt]);

    // load canvas topology
    tiles.setTileDimensions(
        o[T_width],
        o[T_height],
        o[T_wcnt],
        o[T_hcnt]
    );

    // matrix layout
    tiles.setLayout( o[T_snake], o[T_vertical], o[T_vflip], o[T_hflip] );
    // tiles layout
    tiles.tileLayout.setLayout(o[T_tsnake], o[T_tvertical], o[T_tvflip], o[T_thflip]);

    return _start_rmt_engine();
}

bool LEDDisplay::_start_rmt_engine(){
  // RMT engine setup
  if (_gpio == -1){
      LOGW(T_Display, println, "Won't run on GPIO -1");
      return false;      // won't run on disabled pin
  }

  LOGD(T_Display, printf, "run on GPIO %d\n", _gpio);

  // create new led strip object using our configured pin
  _dengine = new ESP32RMTDisplayEngine(_gpio, _color_ordr, tiles.canvas_w() * tiles.canvas_h());

  // Attach logical canvases (effect canvas and composite output canvas) with
  // the matrix layout mapper. Overlays draw into _gfx (_outfb), never into the
  // effect framebuffer.
  if (!_canvas){
    _setup_buffers(tiles.canvas_w(), tiles.canvas_h());
    auto remap = [this](unsigned w, unsigned h, unsigned x, unsigned y) -> size_t { return this->tiles.transpose(w, h, x, y); };
    _canvas->setRemapFunction(remap);
    _outfb->setRemapFunction(remap);
    _start_compositor();
  }

  brightness(_brt);   // reset FastLED brightness level

  print_stripe_cfg();

  return true;
}

bool LEDDisplay::_start_hub75(const JsonDocument& doc){
    if (_dengine) return false;

    const JsonVariantConst h = doc[T_hub75];
    if (h.isNull()) {
        LOGE(T_Display, println, "HUB75 selected but /display.json has no hub75 settings");
        return false;
    }
    // Mark the engine type before any driver validation/start. Otherwise a
    // failed driver leaves _etype at the ws2812 default and the WebUI reports
    // the lamp as a ws2812 strip after reboot.
    _etype = engine_t::hub75;

    // Pin map comes from the WebUI. Missing/-1 fields keep the historical
    // DP3264S wiring, so the defaults below are only a fallback.
    Hub75Pins ui_pins;
    hub75_read_pins(doc, ui_pins);

    // IDs 0..5 are the original MatrixPanel_I2S_DMA drivers. ID 6 was the
    // DP3264S bit-bang backend and is no longer built; old configs are
    // migrated to the DMA backend so the panel does not stay dark.
    const int driver = h[T_shift_drv] | 0;
    if (driver == 6) {
#if defined(CONFIG_IDF_TARGET_ESP32S3)
        LOGW(T_Display, println, "DP3264S bit-bang driver removed, using DMA driver 8");
        return _start_dp3264s_dma(ui_pins);
#else
        LOGE(T_Display, println, "DP3264S/FM6373 S-PWM drivers are not available on ESP32 (S3 only)");
        return false;
#endif
    }
#if defined(CONFIG_IDF_TARGET_ESP32S3)
    if (driver == 7) return _start_fm6373(ui_pins);
    if (driver == 8) return _start_dp3264s_dma(ui_pins);
    if (driver == 9) return _start_dp3264s_ring(ui_pins);
#else
    if (driver == 7 || driver == 8 || driver == 9) {
        LOGE(T_Display, printf, "HUB75 driver %d is ESP32-S3 only; select driver 0..5\n", driver);
        return false;
    }
#endif

#ifndef LEDFB_WITH_HUB75_I2S
    LOGE(T_Display, println, "HUB75 I2S backend is disabled in build flags");
    return false;
#else
    if (driver < 0 || driver > 5) {
        LOGE(T_Display, printf, "Unsupported HUB75 driver ID: %d\n", driver);
        return false;
    }

    const uint16_t w = h[T_width] | 64;
    const uint16_t height = h[T_height] | 32;
    const HUB75_I2S_CFG::i2s_pins pins = {
        ui_pins.r1, ui_pins.g1, ui_pins.b1,
        ui_pins.r2, ui_pins.g2, ui_pins.b2,
        ui_pins.a,  ui_pins.b,
        ui_pins.c,  ui_pins.d,
        ui_pins.e,  ui_pins.lat,
        ui_pins.oe, ui_pins.clk
    };
    const int required_pins[] = {
        pins.r1, pins.g1, pins.b1, pins.r2, pins.g2, pins.b2,
        pins.lat, pins.oe, pins.clk
    };
    for (int pin : required_pins) {
        if (pin < 0) {
            LOGE(T_Display, println,
                 "HUB75 I2S needs RGB1/2, CLK, LAT and OE pins configured");
            return false;
        }
    }

    const int clk_rate = h[T_clk_rate] | 8000000;
    const auto clk = (clk_rate == 16000000 || clk_rate == 20000000)
        ? static_cast<HUB75_I2S_CFG::clk_speed>(clk_rate)
        : HUB75_I2S_CFG::HZ_8M;
    const auto shift_driver =
        static_cast<HUB75_I2S_CFG::shift_driver>(driver);

    HUB75_I2S_CFG cfg(
        w, height, 1, pins, shift_driver, HUB75_I2S_CFG::TYPE138, true, clk,
        (uint8_t)(h[T_lat_blank] | 2),
        h[T_clk_phase],
        (uint16_t)(h[T_min_refresh] | 60),
        (uint8_t)(h[T_color_depth] | 6));

    _etype = engine_t::hub75;
    tiles.setTileDimensions(w, height, 1, 1);
    LOGI(T_Display, printf, "starting generic HUB75 I2S engine %ux%u driver=%d\n",
         w, height, driver);

    // Double buffering is required to avoid flicker while updating pixels.
    // If there is not enough RAM for two DMA framebuffers (old ESP32 without
    // PSRAM), fall back to a single buffer instead of refusing to start.
    auto *i2s_engine = new LegacyHUB75I2SDisplayEngine(cfg);
    if (!i2s_engine->ready()) {
        delete i2s_engine;
        LOGW(T_Display, println, "HUB75 I2S double buffer failed (low RAM), retrying single buffer");
        cfg.double_buff = false;
        i2s_engine = new LegacyHUB75I2SDisplayEngine(cfg);
        if (!i2s_engine->ready()) {
            delete i2s_engine;
            LOGE(T_Display, println, "MatrixPanel_I2S_DMA initialization failed");
            return false;
        }
    }

    _dengine = i2s_engine;
    _setup_buffers(w, height);
    _start_compositor();
    brightness(_brt);
    return true;
#endif
}

#if defined(CONFIG_IDF_TARGET_ESP32S3)
bool LEDDisplay::_start_fm6373(const Hub75Pins &p) {
    if (_dengine) return false;

    FM6373_DisplayEngine::Pins fp;
    fp.r0 = p.r1; fp.g0 = p.g1; fp.b0 = p.b1;
    fp.r1 = p.r2; fp.g1 = p.g2; fp.b1 = p.b2;
    fp.clk = p.clk; fp.lat = p.lat; fp.oe = p.oe;
    fp.a = p.a; fp.b = p.b; fp.c = p.c;
    fp.pclk = p.fmclk;
    fp.gain = p.fmgain;

    const int8_t used[] = {fp.r0, fp.g0, fp.b0, fp.r1, fp.g1, fp.b1,
                           fp.a, fp.b, fp.c, fp.clk, fp.lat, fp.oe};
    if (!hub75_pins_valid(used, sizeof(used), -1, 48)) {
        LOGE(T_Display, println, "FM6373: invalid or duplicate HUB75 pins (GPIO 0..48)");
        return false;
    }

    _etype = engine_t::hub75;
    constexpr uint16_t w = 128;
    constexpr uint16_t h = 64;
    tiles.setTileDimensions(w, h, 1, 1);

    LOGI(T_Display, printf,
         "starting FM6373 DMA engine %ux%u pclk=%u pins R1=%d G1=%d B1=%d R2=%d G2=%d B2=%d CLK=%d LAT=%d OE=%d A=%d B=%d C=%d\n",
         w, h, (unsigned)fp.pclk, fp.r0, fp.g0, fp.b0, fp.r1, fp.g1, fp.b1,
         fp.clk, fp.lat, fp.oe, fp.a, fp.b, fp.c);
    _dengine = new FM6373_DisplayEngine(fp);
    _setup_buffers(w, h);
    _start_compositor();
    brightness(_brt);
    return true;
}

bool LEDDisplay::_start_dp3264s_dma(const Hub75Pins &p) {
    if (_dengine) return false;

    const DP3264S_DMA_Pins dp = dp3264s_pins(p);
    const int8_t used[] = {dp.r0, dp.g0, dp.b0, dp.r1, dp.g1, dp.b1,
                           dp.a, dp.b, dp.c, dp.d, dp.clk, dp.lat, dp.oe};
    if (!hub75_pins_valid(used, sizeof(used), dp.pclk)) {
        LOGE(T_Display, println, "DP3264S DMA: invalid or duplicate HUB75 pins");
        return false;
    }

    _etype = engine_t::hub75;
    constexpr uint16_t w = 128;
    constexpr uint16_t h = 64;
    tiles.setTileDimensions(w, h, 1, 1);

    LOGI(T_Display, printf,
         "starting DP3264S DMA engine %ux%u pins R1=%d G1=%d B1=%d R2=%d G2=%d B2=%d CLK=%d LAT=%d OE=%d A=%d B=%d C=%d D=%d PCLK=%d\n",
         w, h, dp.r0, dp.g0, dp.b0, dp.r1, dp.g1, dp.b1,
         dp.clk, dp.lat, dp.oe, dp.a, dp.b, dp.c, dp.d, dp.pclk);
    auto *eng = new DP3264S_DMA_DisplayEngine(dp);
    if (!eng->ready()) {
        delete eng;
        LOGE(T_Display, println, "DP3264S DMA init failed (PSRAM/LCD_CAM)");
        return false;
    }
    _dengine = eng;
    _setup_buffers(w, h);
    // DP3264S DMA builder/sender tasks run on core 1 (same as effectworker);
    // keep the compositor there at the same priority as before v4.2.67.
    // Running it concurrently on core 0 contends with LCD_CAM/GDMA PSRAM
    // streaming and causes periodic flicker on the 3264 panel.
    _start_compositor(CONFIG_ARDUINO_RUNNING_CORE, 1);
    brightness(_brt);
    return true;
}

bool LEDDisplay::_start_dp3264s_ring(const Hub75Pins &p) {
    if (_dengine) return false;

    const DP3264S_DMA_Pins dp = dp3264s_pins(p);
    const int8_t used[] = {dp.r0, dp.g0, dp.b0, dp.r1, dp.g1, dp.b1,
                           dp.a, dp.b, dp.c, dp.d, dp.clk, dp.lat, dp.oe};
    if (!hub75_pins_valid(used, sizeof(used), dp.pclk)) {
        LOGE(T_Display, println, "DP3264S ring: invalid or duplicate HUB75 pins");
        return false;
    }

    _etype = engine_t::hub75;
    constexpr uint16_t w = 128;
    constexpr uint16_t h = 64;
    tiles.setTileDimensions(w, h, 1, 1);

    LOGI(T_Display, printf,
         "starting DP3264S continuous DMA engine %ux%u CLK=%d LAT=%d OE=%d A=%d B=%d C=%d D=%d\n",
         w, h, dp.clk, dp.lat, dp.oe, dp.a, dp.b, dp.c, dp.d);
    auto *eng = new DP3264S_Ring_DisplayEngine(dp);
    if (!eng->ready()) {
        delete eng;
        LOGE(T_Display, println, "DP3264S ring DMA init failed, fallback to driver 8");
        return _start_dp3264s_dma(p);
    }
    _dengine = eng;
    _setup_buffers(w, h);
    _start_compositor();
    brightness(_brt);
    return true;
}

#endif

/*
std::shared_ptr< LedFB<uint16_t> > LEDDisplay::getOverlay(){
  auto instance = _ovr.lock();

  // if engine or canvas does not exist (yet) just return empty obj here
  if (!_dengine || !_canvas)
    return instance;

  if (!instance){
    // no overlay exist at the moment, let's create one
    //instance = std::make_shared< LedFB<CRGB> >(tiles.canvas_w(), tiles.canvas_h(), _dengine->getOverlay());
    instance = std::make_shared< LedFB<uint16_t> >( tiles.canvas_w(), tiles.canvas_h(), std::make_shared<PixelDataBuffer<uint16_t>>(tiles.canvas_w() * tiles.canvas_h()) );

    if (_etype == engine_t::ws2812){
        // set topology mapper
        instance->setRemapFunction( [this](unsigned w, unsigned h, unsigned x, unsigned y) -> size_t { return this->tiles.transpose(w, h, x, y); } );
    }

    // add instance watcher
    _ovr = instance;
  }
  return instance;
}
*/

void LEDDisplay::updateStripeLayout(uint16_t w, uint16_t h, uint16_t wcnt, uint16_t hcnt,
                            bool snake, bool vert, bool vmirr, bool hmirr,
                            bool tsnake, bool tvert, bool tvmirr, bool thmirr){

    if (_etype == engine_t::hub75) return;   // no resize for HUB75 driver

    tiles.setLayout(snake, vert, vmirr, hmirr);
    tiles.tileLayout.setLayout(tsnake, tvert, tvmirr, thmirr);

    // start rmt, if has not been started yet
    if (!_start_rmt_engine()){
        LOG(println, "can't start RMT engine");
    }

    // check if I really need to resize LED buffer
    if (w != tiles.tile_w() || h != tiles.tile_h() || wcnt != tiles.tile_wcnt() || hcnt != tiles.tile_hcnt()){
        if (!_dengine) return;  // no engine running

        std::lock_guard<std::mutex> lock(_dbuff_mtx);
        _dengine->clear();
        if (_canvas) _canvas->resize(w*wcnt, h*hcnt);
        if (_outfb) _outfb->resize(w*wcnt, h*hcnt);
        if (_snap) _snap->resize((size_t)w*wcnt*h*hcnt);
        if (_outfb) _gfx = std::make_shared<LedFB_GFX>(_outfb);
        tiles.setTileDimensions(w, h, wcnt, hcnt);
    }
    print_stripe_cfg();
}

uint8_t LEDDisplay::brightness(uint8_t brt){
    _brt = brt;
    return _dengine ? _dengine->brightness(brt) : brt;
};


uint8_t LEDDisplay::brightness(){
  return _etype == engine_t::hub75 ? _brt : FastLED.getBrightness();
}

void LEDDisplay::print_stripe_cfg(){
    LOGD(T_Display, printf, "Stripe layout W=%dx%d, H=%dx%d\n", tiles.tile_w(), tiles.tile_wcnt(), tiles.tile_h(), tiles.tile_hcnt() );
    LOGD(T_Display, printf, "Matrix: snake:%o, vert:%d, vflip:%d, hflip:%d\n", tiles.snake(), tiles.vertical(), tiles.vmirror(), tiles.hmirror() );
    LOGD(T_Display, printf, "Tiles: snake:%o, vert:%d, vflip:%d, hflip:%d\n", tiles.tileLayout.snake(), tiles.tileLayout.vertical(), tiles.tileLayout.vmirror(), tiles.tileLayout.hmirror() );
}

void LEDDisplay::setCurrentLimit(uint32_t i){
    //fastled_current_limit = i < FASTLED_MIN_CURRENT ? FASTLED_MIN_CURRENT : i;
    fastled_current_limit = i;
    FastLED.setMaxPowerInVoltsAndMilliamps(FASTLED_VOLTAGE, i);
}

void LEDDisplay::setColorOrder(int order){

    EOrder c_order;

    switch(order){
        case 1 :
            c_order = RBG;
            break;
        case 2 :
            c_order = GRB;
            break;
        case 3 :
            c_order = GBR;
            break;
        case 4 :
            c_order = BRG;
            break;
        case 5 :
            c_order = BGR;
            break;
        default :
            c_order = RGB;
    };

    _color_ordr = c_order;
}

int LEDDisplay::getColorOrder() const {
    switch(static_cast<uint32_t>(_color_ordr)){
        case 1 :
            return RBG;
        case 2 :
            return GRB;
        case 3 :
            return GBR;
        case 4 :
            return BRG;
        case 5 :
            return BGR;
        default :
            return RGB;
    };
}

void LEDDisplay::_setup_buffers(uint16_t w, uint16_t h){
  if (!_dengine) return;
  _outbuf = _dengine->getBuffer();
  if (!_outbuf) return;
  _effbuf = std::make_shared<PixelDataBuffer<CRGB>>((size_t)w * h);
  _snap   = std::make_shared<PixelDataBuffer<CRGB>>((size_t)w * h);
  _canvas = std::make_shared<LedFB<CRGB>>(w, h, _effbuf);
  _outfb  = std::make_shared<LedFB<CRGB>>(w, h, _outbuf);
  _gfx    = std::make_shared<LedFB_GFX>(_outfb);
}

void LEDDisplay::_start_compositor(int core, int prio_off){
  if (_comp_task) return;
  if (xTaskCreatePinnedToCore(_compositorTask, "disp_comp", 6144, this,
                              tskIDLE_PRIORITY + prio_off, &_comp_task, core) != pdPASS){
    _comp_task = nullptr;
    LOGE(T_Display, println, "failed to start display compositor task");
  } else {
    LOGI(T_Display, println, "display compositor started (50 Hz)");
  }
}

void LEDDisplay::_compositorTask(void* arg){
  static_cast<LEDDisplay*>(arg)->_compositorLoop();
}

void LEDDisplay::_compositorLoop(){
  TickType_t last = xTaskGetTickCount();
  const TickType_t period = pdMS_TO_TICKS(20);   // 50 Hz output cadence
  for (;;){
    if (xTaskDelayUntil(&last, period) != pdTRUE)
      vTaskDelay(1);                 // never busy-loop: keep IDLE/WDT alive
    if (_comp_active) show();
  }
}

void LEDDisplay::publishEffectFrame(){
  if (!_effbuf || !_snap) return;
  std::lock_guard<std::mutex> lock(_snap_mtx);
  const size_t n = std::min(_effbuf->size(), _snap->size());
  if (n)
    memcpy(_snap->data().data(), _effbuf->data().data(), n * sizeof(CRGB));
}

void LEDDisplay::setEffectActive(bool active){
  if (!active){
    _comp_active = false;
    if (_snap){
      std::lock_guard<std::mutex> lock(_snap_mtx);
      _snap->clear();
    }
  } else {
    _comp_active = true;
  }
}

void LEDDisplay::clear(){
  std::lock_guard<std::mutex> lock(_dbuff_mtx);
  if (_effbuf) _effbuf->clear();
  if (_snap){
    std::lock_guard<std::mutex> slock(_snap_mtx);
    _snap->clear();
  }
  if (_outbuf) _outbuf->clear();
  if (_dengine) _dengine->clear();
}

void LEDDisplay::show(){
  if (!_dengine || !_outbuf || !_snap) return;
  std::lock_guard<std::mutex> lock(_dbuff_mtx);

  // 1. Copy the latest completed effect frame into the output canvas.
  {
    std::lock_guard<std::mutex> slock(_snap_mtx);
    const size_t n = std::min(_snap->size(), _outbuf->size());
    if (n)
      memcpy(_outbuf->data().data(), _snap->data().data(), n * sizeof(CRGB));
  }

  // 2. Draw all overlays on top of a fresh copy of the effect frame.
  // Take a snapshot of the overlay list under the stack lock and call the
  // callbacks without holding it. Module callbacks use blocking locks on their
  // own mutexes, so a frame is never skipped due to module update contention
  // (and no lock-order inversion with attach/detach is possible).
  std::vector<overlay_cb_t> callbacks;
  {
    std::lock_guard<std::mutex> slock(_stack_mtx);
    callbacks.assign(_stack.begin(), _stack.end());
  }
  int soloPos = -1;
  for (int i = 0; i < (int)callbacks.size(); ++i)
    if (callbacks[i].solo) soloPos = i;
  if (soloPos >= 0) {
    if (callbacks[soloPos].callback) callbacks[soloPos].callback(_gfx.get());
  } else {
    for (auto &s : callbacks)
      if (s.callback) s.callback(_gfx.get());
  }

  // 3. Submit the composed frame to the panel backend.
  _dengine->show();
};

void LEDDisplay::canvasProtect(bool v){
  // The effect working canvas and output canvas are always separate now, so
  // the legacy copy/flip double-buffer hack is not needed. Keep this method
  // as a no-op for existing callers (effect switch / stop).
  (void)v;
  _use_db = false;
}

void LEDDisplay::attachOverlay( overlay_cb_t f){
  //LOGV(T_Display, printf, "new ovr:%u\n", &f);
  std::lock_guard<std::mutex> lock(_stack_mtx);
  auto cb = std::find_if(_stack.begin(), _stack.end(), [&f](const overlay_cb_t& fn){ return f.id == fn.id; } );
  if (cb == _stack.end()){
    LOGD(T_Display, printf, "add overlay: %u (layer %d)\n", f.id, (int)f.layer);
    // keep list sorted by layer ascending; same-layer overlays keep insertion order
    auto pos = std::find_if(_stack.begin(), _stack.end(), [&f](const overlay_cb_t& fn){ return fn.layer > f.layer; } );
    _stack.insert(pos, f);
  } else {
    LOGV(T_Display, println, "overlay cb already exist");
  }
}

// Call only from an overlay callback (show() holds the stack lock) or while
// no concurrent render is running.
bool LEDDisplay::hasOverlayBelow(int8_t layer) const {
  std::lock_guard<std::mutex> lock(_stack_mtx);
  for (const auto& s : _stack) {
    if (s.solo) return false;
    if (s.layer < layer) return true;
  }
  return false;
}

void LEDDisplay::detachOverlay( uint32_t id){
  //LOGV(T_Display, printf, "try remove ovr:%u\n", *(long *)(char *)&f);
  std::lock_guard<std::mutex> lock(_stack_mtx);
  auto cb = std::find_if(_stack.cbegin(), _stack.cend(), [id](const overlay_cb_t& fn){ return id == fn.id; } );
  if ( cb != _stack.cend() ){
    LOGD(T_Display, printf, "remove overlay: %u\n", id);
    _stack.erase(cb);
  } else {
    LOGV(T_Display, println, "overlay cb not found!");
  }
}


// template to compare std::function pointee
// https://stackoverflow.com/questions/20833453/comparing-stdfunctions-for-equality


/*
void LEDDisplay::overlay_render(){
  if (_ovr.expired()) return;

  // need to apply overlay on canvas
  auto ovr = _ovr.lock();
  if (_canvas->size() != ovr->size()) return;  // a safe-check for buffer sizes

  // since overlay has same remapping function, I could simply apply it pixel to pixel
  for (size_t i = 0; i != _canvas->size();  ++i ){
    _canvas->at(i) = LedFB_GFX::colorCRGB( ovr->at(i) );
  }

  // draw non key-color pixels from canvas, otherwise from overlay
  for (size_t y = 0; y != _canvas->h();  ++y )
    for (size_t x = 0; x != _canvas->w();  ++x ){
      //CRGB c = ovr->at(i) == _transparent_color ? _canvas->at(i) : ovr->at(i);
      if (ovr->at(x, y)) // if pixel in overlay is not 'black', draw it on canvas
        _canvas->  at(x, y) = LedFB_GFX::colorCRGB( ovr->at(x, y) );
        //_canvas->hub75.drawPixelRGB888( i % canvas->hub75.getCfg().mx_width, i / canvas->hub75.getCfg().mx_width, c.r, c.g, c.b);
    }
}
*/


// my display object
LEDDisplay display;
