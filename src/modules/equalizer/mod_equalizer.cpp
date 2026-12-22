#include "mod_equalizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <math.h>

#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "log.h"
#include "gfx_helpers.hpp"

// Graphic visualizer styles adapted from AnimatedPixelClock v2.4.2
// (https://github.com/Keralots/AnimatedPixelClock, MIT License), driven by
// the local microphone FFT/waveform instead of the PC companion stream.

namespace {

inline uint16_t rgb565i(int r, int g, int b) {
    if (r < 0) r = 0; if (r > 255) r = 255;
    if (g < 0) g = 0; if (g > 255) g = 255;
    if (b < 0) b = 0; if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

} // namespace

EqualizerModule::EqualizerModule() : GenericModule(T_equalizer, true) {
}

EqualizerModule::~EqualizerModule() {
    stop();
#if defined(EQUALIZER_MIC) && EQUALIZER_MIC
    _deinit_i2s();
    _deinit_adc();
#endif
}

void EqualizerModule::load_cfg(JsonVariantConst cfg) {
    bool input_changed = false;
    bool i2s_reinit = false;
    bool adc_reinit = false;
    bool was_running = (_task != nullptr) || _attached;
    {
        std::lock_guard<std::mutex> lock(_mtx);

        const uint8_t old_input = _input;
        const uint8_t old_adc_pin = _adc_pin;
        const int16_t old_bck = _pin_bck, old_ws = _pin_ws, old_sd = _pin_sd;

        const uint8_t input = (uint8_t)(cfg["input"] | _input);
        const uint8_t adc_pin = (uint8_t)(cfg["adc_pin"] | _adc_pin);
        _input = input ? 1 : 0;
        _adc_pin = (adc_pin >= 1 && adc_pin <= 2) ? adc_pin : 1;

        const int16_t bck = (int16_t)(cfg["bck"] | _pin_bck);
        const int16_t ws = (int16_t)(cfg["ws"] | _pin_ws);
        const int16_t sd = (int16_t)(cfg["sd"] | _pin_sd);
        if (bck >= 0 && bck <= 48) _pin_bck = bck;
        if (ws >= 0 && ws <= 48) _pin_ws = ws;
        if (sd >= 0 && sd <= 48) _pin_sd = sd;

        _bands = (uint8_t)(cfg["bands"] | _bands);
        if (_bands < 4) _bands = 4;
        if (_bands > MAX_BANDS) _bands = MAX_BANDS;
        _gain = (uint8_t)(cfg["gain"] | _gain);
        if (_gain < 1) _gain = 1;
        if (_gain > 30) _gain = 30;
        _decay = (uint8_t)(cfg["decay"] | _decay);
        if (_decay < 1) _decay = 1;
        if (_decay > 10) _decay = 10;
        _peak = cfg["peak"] | _peak;

        int style = cfg["style"] | _style;
        if (!(style == 0 || style == 1 || style == 2 || style == 3 || style == 5 || style == 6))
            style = 0;
        _style = (uint8_t)style;

        _color_low = (uint16_t)(cfg["color_low"] | _color_low);
        _color_mid = (uint16_t)(cfg["color_mid"] | _color_mid);
        _color_peak = (uint16_t)(cfg["color_peak"] | _color_peak);
        _scope_grid = cfg["scope_grid"] | _scope_grid;
        _scope_fill = cfg["scope_fill"] | _scope_fill;
        _scope_flat = cfg["scope_flat"] | _scope_flat;
        int st = cfg["scope_trail"] | _scope_trail;
        if (st < 0) st = 0;
        if (st > 4) st = 3;
        _scope_trail = (uint8_t)st;
        int sg = cfg["scope_gain"] | _scope_gain;
        if (sg < 50) sg = 50;
        if (sg > 200) sg = 200;
        _scope_gain = (uint8_t)sg;

        _x = (int16_t)(cfg["x"] | _x);
        _y = (int16_t)(cfg["y"] | _y);
        _w = (uint16_t)(cfg["width"] | _w);
        _h = (uint16_t)(cfg["height"] | _h);
        if (_w < 8) _w = 8;
        if (_w > 128) _w = 128;
        if (_h < 4) _h = 4;
        if (_h > 64) _h = 64;
        if (_x < 0) _x = 0;
        if (_x > (int16_t)(128 - _w)) _x = 128 - _w;
        if (_y < 0) _y = 0;
        if (_y > (int16_t)(64 - _h)) _y = 64 - _h;
        _gap = (uint8_t)(cfg["gap"] | _gap);
        if (_gap > 4) _gap = 4;
        _alpha = (uint8_t)(cfg["alpha"] | _alpha);

        input_changed = (_input != old_input);
#if defined(EQUALIZER_MIC) && EQUALIZER_MIC
        // Handles are cached across input switches and module stop/start.
        // Re-open only when the pin configuration of an already open input
        // has actually changed.
        i2s_reinit = (_rx && (_pin_bck != old_bck || _pin_ws != old_ws || _pin_sd != old_sd));
        adc_reinit = (_adc && _adc_pin != old_adc_pin);
#endif

        for (int i = 0; i < MAX_BANDS; ++i) {
            _level[i] = 0;
            _peak_level[i] = 0;
            _raw[i] = 0;
        }
        _viz_reset = true;
    }

    if (input_changed || i2s_reinit || adc_reinit) {
        if (was_running)
            stop();     // stops the task and overlay, keeps input handles alive
#if defined(EQUALIZER_MIC) && EQUALIZER_MIC
        if (i2s_reinit) _deinit_i2s();
        if (adc_reinit) _deinit_adc();
#endif
        if (was_running)
            start();
    }
}
void EqualizerModule::generate_cfg(JsonVariant cfg) const {
    std::lock_guard<std::mutex> lock(_mtx);
    cfg["input"] = _input;
    cfg["adc_pin"] = _adc_pin;
    cfg["bck"] = _pin_bck;
    cfg["ws"] = _pin_ws;
    cfg["sd"] = _pin_sd;
    cfg["bands"] = _bands;
    cfg["gain"] = _gain;
    cfg["decay"] = _decay;
    cfg["peak"] = _peak;
    cfg["style"] = _style;
    cfg["color_low"] = _color_low;
    cfg["color_mid"] = _color_mid;
    cfg["color_peak"] = _color_peak;
    cfg["scope_grid"] = _scope_grid;
    cfg["scope_fill"] = _scope_fill;
    cfg["scope_flat"] = _scope_flat;
    cfg["scope_trail"] = _scope_trail;
    cfg["scope_gain"] = _scope_gain;
    cfg["x"] = _x;
    cfg["y"] = _y;
    cfg["width"] = _w;
    cfg["height"] = _h;
    cfg["gap"] = _gap;
    cfg["alpha"] = _alpha;
}

#if defined(EQUALIZER_MIC) && EQUALIZER_MIC
bool EqualizerModule::_init_i2s() {
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    if (i2s_new_channel(&chan_cfg, nullptr, &_rx) != ESP_OK) {
        _rx = nullptr;
        return false;
    }

    i2s_std_config_t cfg = {};
    cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000);
    cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
    cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    cfg.gpio_cfg.bclk = (gpio_num_t)_pin_bck;
    cfg.gpio_cfg.ws = (gpio_num_t)_pin_ws;
    cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
    cfg.gpio_cfg.din = (gpio_num_t)_pin_sd;

    if (i2s_channel_init_std_mode(_rx, &cfg) != ESP_OK) {
        i2s_del_channel(_rx);
        _rx = nullptr;
        return false;
    }
    if (i2s_channel_enable(_rx) != ESP_OK) {
        i2s_del_channel(_rx);
        _rx = nullptr;
        return false;
    }
    _init_bck = _pin_bck;
    _init_ws = _pin_ws;
    _init_sd = _pin_sd;
    return true;
}

void EqualizerModule::_deinit_i2s() {
    _init_bck = _init_ws = _init_sd = -1;
    if (!_rx) return;
    i2s_channel_disable(_rx);
    i2s_del_channel(_rx);
    _rx = nullptr;
}

bool EqualizerModule::_init_adc() {
    adc_continuous_handle_cfg_t hcfg = {};
    hcfg.max_store_buf_size = FFT_SAMPLES * 4 * 2;
    hcfg.conv_frame_size = FFT_SAMPLES * 4;
    if (adc_continuous_new_handle(&hcfg, &_adc) != ESP_OK) {
        _adc = nullptr;
        return false;
    }

    adc_digi_pattern_config_t pattern = {};
    pattern.atten = ADC_ATTEN_DB_12;
    pattern.channel = (uint8_t)(_adc_pin - 1);
    pattern.unit = ADC_UNIT_1;
    pattern.bit_width = ADC_BITWIDTH_12;

    adc_continuous_config_t cfg = {};
    cfg.pattern_num = 1;
    cfg.adc_pattern = &pattern;
    cfg.sample_freq_hz = 16000;
    cfg.conv_mode = ADC_CONV_SINGLE_UNIT_1;
    cfg.format = ADC_DIGI_OUTPUT_FORMAT_TYPE2;

    if (adc_continuous_config(_adc, &cfg) != ESP_OK) {
        adc_continuous_deinit(_adc);
        _adc = nullptr;
        return false;
    }
    if (adc_continuous_start(_adc) != ESP_OK) {
        adc_continuous_deinit(_adc);
        _adc = nullptr;
        return false;
    }
    _init_adc_pin = _adc_pin;
    return true;
}

void EqualizerModule::_deinit_adc() {
    _init_adc_pin = 0;
    if (!_adc) return;
    adc_continuous_stop(_adc);
    adc_continuous_deinit(_adc);
    _adc = nullptr;
}

void EqualizerModule::_process(const float* samples, size_t n) {
    if (!_fft || !_fft_real || !_fft_imag) return;
    n = std::min(n, (size_t)FFT_SAMPLES);
    if (!n) return;

    double mean = 0;
    for (size_t i = 0; i < n; ++i)
        mean += samples[i];
    mean /= (double)n;

    // 128-sample waveform for the oscilloscope style.
    uint8_t wave[WAVE_POINTS];
    const float wave_scale = (float)_gain / 8.0f * 2.0f;
    for (int i = 0; i < WAVE_POINTS; ++i) {
        size_t idx = (size_t)((size_t)i * (n - 1) / (WAVE_POINTS - 1));
        float v = clampf(((float)samples[idx] - (float)mean) * wave_scale, -1.0f, 1.0f);
        wave[i] = (uint8_t)lroundf(128.0f + v * 127.0f);
    }

    for (int i = 0; i < FFT_SAMPLES; ++i) {
        _fft_real[i] = ((size_t)i < n) ? (float)(samples[i] - mean) : 0;
        _fft_imag[i] = 0;
    }

    _fft->windowing(FFTWindow::Hann, FFTDirection::Forward);
    _fft->compute(FFTDirection::Forward);
    _fft->complexToMagnitude();

    const float bin_hz = 16000.0f / FFT_SAMPLES;
    const float fmin = 60.0f;
    const float fmax = 7500.0f;
    const float ratio = fmax / fmin;

    std::lock_guard<std::mutex> lock(_mtx);
    const float gain = _gain / 8.0f;
    const float release = 0.55f + 0.04f * _decay;

    for (int b = 0; b < MAX_BANDS; ++b) {
        const float f0 = fmin * powf(ratio, (float)b / MAX_BANDS);
        const float f1 = fmin * powf(ratio, (float)(b + 1) / MAX_BANDS);
        int i0 = std::max(1, (int)(f0 / bin_hz));
        int i1 = std::min(FFT_SAMPLES / 2 - 1, (int)(f1 / bin_hz));
        if (i1 < i0) i1 = i0;

        float mag = 0;
        for (int i = i0; i <= i1; ++i) mag += _fft_real[i];
        mag /= (float)(i1 - i0 + 1);

        const float db = 20.0f * log10f(mag + 1e-6f);
        float lvl = (db + 60.0f) / 60.0f * gain;
        if (lvl < 0) lvl = 0;
        if (lvl > 1) lvl = 1;

        float &old = _level[b];
        old = (lvl > old) ? old * 0.35f + lvl * 0.65f
                         : old * release + lvl * (1.0f - release);
        if (old > _peak_level[b])
            _peak_level[b] = old;
        else
            _peak_level[b] = std::max(0.0f, _peak_level[b] - 0.008f);
        _raw[b] = (uint8_t)(old * 255.0f);
    }
    ++_raw_serial;
    memcpy(_wave, wave, sizeof(_wave));
    _wave_valid = true;
    ++_wave_serial;
}

void EqualizerModule::_run_task() {
    float* samples = _samples;
    if (!samples) {
        _task = nullptr;
        vTaskDelete(nullptr);
        return;
    }
    uint32_t errors = 0;
    while (_run) {
        if (_input == 1) {
            if (!_adc) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            uint32_t ret = 0;
            esp_err_t err = adc_continuous_read(_adc, _adc_buf, sizeof(_adc_buf), &ret, 100);
            if (err != ESP_OK || ret < 4 || ret > sizeof(_adc_buf)) {
                if (++errors >= 30 && _run) {
                    // Recover a stalled ADC stream without blocking the UI.
                    _deinit_adc();
                    if (_run && !_init_adc())
                        LOGW(T_equalizer, println, "ADC microphone recovery failed");
                    errors = 0;
                    continue;
                }
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            errors = 0;
            const uint32_t frames = ret / 4;
            auto* p = reinterpret_cast<adc_digi_output_data_t*>(_adc_buf);
            size_t n = 0;
            for (uint32_t i = 0; i < frames && n < FFT_SAMPLES; ++i) {
                if (p[i].type2.unit == 0 && p[i].type2.channel == (uint32_t)(_adc_pin - 1))
                    samples[n++] = ((int)p[i].type2.data - 2048) / 2048.0f;
            }
            if (n) _process(samples, n);
        } else {
            if (!_rx) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            size_t bytes = 0;
            esp_err_t err = i2s_channel_read(_rx, _i2s_buf, sizeof(_i2s_buf), &bytes, 100);
            if (err != ESP_OK || bytes < 4 || bytes > sizeof(_i2s_buf)) {
                if (++errors >= 30 && _run) {
                    // Re-open a stalled INMP441 channel once every ~3 s. This
                    // clears a wedged DMA queue after long rendering stalls or
                    // after returning from the ADC input.
                    LOGW(T_equalizer, println, "I2S microphone timeout, reinitializing");
                    _deinit_i2s();
                    if (_run && !_init_i2s())
                        LOGW(T_equalizer, println, "I2S microphone recovery failed");
                    errors = 0;
                    continue;
                }
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            errors = 0;
            const size_t n = std::min(bytes / sizeof(int32_t), (size_t)FFT_SAMPLES);
            for (size_t i = 0; i < n; ++i)
                samples[i] = (float)(_i2s_buf[i] >> 8) / 8388608.0f;
            _process(samples, n);
        }
    }
    _task = nullptr;
    vTaskDelete(nullptr);
}
void EqualizerModule::_task_entry(void* arg) {
    static_cast<EqualizerModule*>(arg)->_run_task();
}
#endif

void EqualizerModule::start() {
    #if !defined(EQUALIZER_MIC) || !EQUALIZER_MIC
    LOGW(T_equalizer, println, "equalizer microphone is available only in the 16 MB build");
    return;
    #else
    if (_input == 1) {
        if (!_adc && !_init_adc()) {
            LOGE(T_equalizer, println, "ADC microphone init failed (check GPIO1/2)");
            return;
        }
    } else {
        if (!_rx && !_init_i2s()) {
            LOGE(T_equalizer, println, "I2S microphone init failed");
            return;
        }
    }

    if (!_fft_real) {
        _fft_real = (float*)malloc(FFT_SAMPLES * sizeof(float));
        _fft_imag = (float*)malloc(FFT_SAMPLES * sizeof(float));
        _samples  = (float*)malloc(FFT_SAMPLES * sizeof(float));
        if (!_fft_real || !_fft_imag || !_samples) {
            free(_fft_real); free(_fft_imag); free(_samples);
            _fft_real = _fft_imag = _samples = nullptr;
            LOGE(T_equalizer, println, "DSP buffers allocation failed");
            return;
        }
        _fft = std::make_unique<ArduinoFFT<float>>(_fft_real, _fft_imag, FFT_SAMPLES, 16000.0f);
    }

    if (!_attached) {
        _cb.id = (uint32_t)(uintptr_t)this;
        _cb.callback = [this](LedFB_GFX* gfx) { _draw(gfx); };
        _cb.layer = -2;   // equalizer is the bottom-most overlay layer
        display.attachOverlay(_cb);
        _attached = true;
    }

    if (!_task) {
        _run = true;
        if (xTaskCreatePinnedToCore(_task_entry, "equalizer", 12288, this, 1, &_task, 1) != pdPASS) {
            _task = nullptr;
            _run = false;
            LOGE(T_equalizer, println, "failed to create microphone task");
        }
    }
    _viz_reset = true;
    LOGI(T_equalizer, println, "equalizer overlay attached");
    #endif
}

void EqualizerModule::stop() {
    _run = false;
    for (int i = 0; i < 200 && _task; ++i)
        vTaskDelay(pdMS_TO_TICKS(10));
    if (_task) {
        LOGW(T_equalizer, println, "microphone task did not stop in time");
        vTaskDelete(_task);
        _task = nullptr;
    }

#if defined(EQUALIZER_MIC) && EQUALIZER_MIC
    _fft.reset();
    free(_fft_real); free(_fft_imag); free(_samples);
    _fft_real = _fft_imag = _samples = nullptr;
#endif
    // Keep I2S/ADC handles open across stop/start. Re-initializing ADC
    // continuous mode while FM6373 LCD_CAM is streaming visibly breaks panel
    // sync; handles are released only when pins/input are reconfigured or on
    // module destruction.
    if (_attached) {
        display.detachOverlay(_cb.id);
        _attached = false;
    }
    LOGI(T_equalizer, println, "equalizer overlay detached");
}
// ----------------- Classic 32-band EQ (upstream style 0) -----------------
void EqualizerModule::_draw_classic(LedFB_GFX* gfx, const RenderData& rd) {
    const int x0 = _x, y0 = _y, w = _w, h = _h;
    gfxh::fillRect(gfx, x0, y0, w, h, 0);

    const int gap = _gap;
    int bw = (w - (MAX_BANDS - 1) * gap) / MAX_BANDS;
    int use_gap = gap;
    if (bw < 1) { bw = 1; use_gap = 0; }

    const int lowZone = h * 28 / 64;
    const int midZone = h * 45 / 64;

    for (int i = 0; i < MAX_BANDS; ++i) {
        const int x = x0 + i * (bw + use_gap);
        if (x >= x0 + w) break;
        const int draw_w = std::min(bw, x0 + w - x);

        int bh = (int)(rd.level[i] * h);
        if (bh > h) bh = h;
        if (bh > 0) {
            int hLow = std::min(bh, lowZone);
            if (hLow > 0)
                gfxh::fillRect(gfx, x, y0 + h - hLow, draw_w, hLow, _color_low);
            if (bh > lowZone) {
                int hMid = std::min(bh, midZone) - lowZone;
                if (hMid > 0)
                    gfxh::fillRect(gfx, x, y0 + h - lowZone - hMid, draw_w, hMid, _color_mid);
            }
            if (bh > midZone) {
                gfxh::fillRect(gfx, x, y0 + h - bh, draw_w, bh - midZone, _color_peak);
            }
        }
        if (_peak) {
            int py = y0 + h - 1 - (int)(rd.peak[i] * h);
            if (rd.peak[i] > 0.01f && py >= y0 && py < y0 + h)
                gfxh::fillRect(gfx, x, py, draw_w, 1, _color_peak);
        }
    }
}

// ----------------- Neon Mirror (upstream style 1) -----------------
void EqualizerModule::_draw_neon(LedFB_GFX* gfx, const RenderData& rd) {
    const int W = gfx->width(), H = gfx->height();
    const int horizon = H / 2;
    const float sy = H / 64.0f;
    const int step = std::max(1, W / 32);
    const int bw = std::max(1, step - 1);

    for (int i = 0; i < MAX_BANDS; ++i) {
        int h = (int)(rd.level[i] * 24.0f * sy);
        int peak = (int)(rd.peak[i] * 24.0f * sy);
        int x = i * step;
        if (x >= W) break;

        for (int y = 1; y <= h; ++y) {
            if (y % 3 == 0) continue;
            int mix = y * 255 / std::max(1, (int)(24.0f * sy));
            uint16_t upper = rgb565i(40 + mix * 215 / 255, 235 - mix * 185 / 255, 255);
            uint16_t lower = rgb565i(100 + mix * 100 / 255, 20 + mix * 30 / 255, 160);
            gfxh::fillRect(gfx, x, horizon - y, bw, 1, upper);
            int ly = horizon + y;
            if (ly < H)
                gfxh::fillRect(gfx, x, ly, bw, 1, lower);
        }
        if (peak > 1) {
            if (horizon - peak >= 0)
                gfxh::fillRect(gfx, x, horizon - peak, bw, 1, rgb565i(210, 255, 255));
            if (horizon + peak < H)
                gfxh::fillRect(gfx, x, horizon + peak, bw, 1, rgb565i(255, 100, 210));
        }
    }
}

// ----------------- Phosphor Waterfall (upstream style 2) -----------------
void EqualizerModule::_draw_waterfall(LedFB_GFX* gfx, const RenderData& rd) {
    const bool reset = rd.reset;
    static const int WATERFALL_ROWS = 26;
    static uint8_t waterfall[WATERFALL_ROWS][MAX_BANDS];
    static int waterfallHead = 0;
    static unsigned long lastRow = 0;

    const int W = gfx->width(), H = gfx->height();
    const int step = std::max(1, W / 32);
    const int bw = std::max(1, step - 1);
    unsigned long now = millis();

    if (reset) {
        memset(waterfall, 0, sizeof(waterfall));
        waterfallHead = 0;
        lastRow = now - 40;
    }

    unsigned long steps = (now - lastRow) / 40;
    if (steps > 0) {
        lastRow = now - (now - lastRow) % 40;
        if (steps > (unsigned long)WATERFALL_ROWS) steps = WATERFALL_ROWS;
        for (unsigned long s = 0; s < steps; ++s) {
            waterfallHead = (waterfallHead + WATERFALL_ROWS - 1) % WATERFALL_ROWS;
            for (int i = 0; i < MAX_BANDS; ++i)
                waterfall[waterfallHead][i] = (uint8_t)(rd.level[i] * 255.0f);
        }
    }

    for (int row = 0; row < WATERFALL_ROWS; ++row) {
        int fade = 255 - row * 7;
        if (fade < 0) fade = 0;
        int y = row * H / WATERFALL_ROWS;
        int nextY = (row + 1) * H / WATERFALL_ROWS;
        int rh = std::max(1, nextY - y);
        for (int i = 0; i < MAX_BANDS; ++i) {
            int level = waterfall[(waterfallHead + row) % WATERFALL_ROWS][i];
            if (level < 5) continue;
            int r, g, b;
            if (level < 128) { r = 0; g = level * 2; b = level / 2; }
            else if (level < 208) { r = (level - 128) * 2; g = 255; b = 64 + (level - 128); }
            else { r = 255; g = 225 - (level - 208); b = 80 - (level - 208); }
            uint16_t color = rgb565i(r * fade / 255, g * fade / 255, b * fade / 255);
            int x = i * step;
            if (x < W)
                gfxh::fillRect(gfx, x, y, std::min(bw, W - x), rh, color);
        }
    }
}

// ----------------- Purple LED Stage (upstream style 3) -----------------
void EqualizerModule::_draw_stage(LedFB_GFX* gfx, const RenderData& rd) {
    const int W = gfx->width(), H = gfx->height();
    const int cw = W / 32;
    const int ch = H / 16;
    const uint32_t now = millis();

    float bass = 0.0f, treble = 0.0f;
    for (int i = 0; i < 6; ++i) bass += rd.level[i] / 6.0f;
    for (int i = 24; i < MAX_BANDS; ++i) treble += rd.level[i] / 8.0f;

    const float phase = (now % 60000UL) * (6.2831853f / 3000.0f);
    for (int i = 0; i < 32; ++i) {
        float level = rd.level[i];
        float side = (i - 15.5f) / 15.5f;
        float curve = side * side * 3.5f;
        float wave = sinf(i * 0.28f - phase);
        float center = 7.5f + curve + wave * (1.0f + bass * 2.5f);
        float reach = 1.0f + level * 6.0f + bass * 2.0f;
        for (int row = 0; row < H / std::max(1, ch); ++row) {
            float distance = fabsf(row - center);
            float glow = 1.0f - distance / reach;
            if (glow < 0.0f) glow = 0.0f;
            float rim = 1.0f - fabsf(distance - reach) * 1.4f;
            if (rim < 0.0f) rim = 0.0f;
            float light = glow * (0.2f + level * 0.65f) + rim * bass * 0.4f;
            if (light > 1.0f) light = 1.0f;
            int hot = (int)(glow * glow * treble * 160.0f);
            int r = 12 + (int)(light * 210.0f);
            int g = 2 + (int)(light * 24.0f) + hot;
            int b = 24 + (int)(light * 200.0f);
            int x = i * cw + 1;
            int y = row * ch + 1;
            if (cw >= 4 && ch >= 4) {
                uint16_t halo = rgb565i(r / 4, g / 4, b / 4);
                if (x - 1 >= 0 && x + 2 < W) gfxh::fillRect(gfx, x - 1, y, 4, 1, halo);
                if (y - 1 >= 0 && y + 2 < H) gfxh::fillRect(gfx, x, y - 1, 1, 4, halo);
                if (x + 1 < W && y + 1 < H)
                    gfxh::fillRect(gfx, x, y, 2, 2, rgb565i(r, g, b));
            } else if (x < W && y < H) {
                gfxh::fillRect(gfx, x, y, 1, 1, rgb565i(r, g, b));
            }
        }
    }
}

// ----------------- Starfield Overdrive (upstream style 5) -----------------
void EqualizerModule::_draw_starfield(LedFB_GFX* gfx, const RenderData& rd) {
    const uint32_t serial = rd.raw_serial;
    const float dt = rd.dt;
    const bool reset = rd.reset;
    struct MusicStar { float x, y, z; };
    static MusicStar stars[96];
    static float drive = 0, boost = 0, cooldown = 0, phase = 0;
    static float previousBass[8] = {}, fluxAverage = 0, packetAge = 0;
    static uint32_t seenPacket = 0;
    static float trailBaseline[MAX_BANDS] = {};

    auto spawn = [](MusicStar& s) {
        s.x = random(-1000, 1001) / 1000.0f;
        s.y = random(-1000, 1001) / 1000.0f;
        if (fabsf(s.x) + fabsf(s.y) < 0.08f) s.x = 0.12f;
        s.z = random(650, 1001) / 1000.0f;
    };

    float bass = 0, mids = 0;
    for (int i = 0; i < 8; ++i) bass += rd.level[i] / 8.0f;
    for (int i = 8; i < 24; ++i) mids += rd.level[i] / 16.0f;

    if (reset) {
        for (auto& s : stars) { spawn(s); s.z = random(100, 1001) / 1000.0f; }
        for (int i = 0; i < 8; ++i) previousBass[i] = rd.raw[i] / 255.0f;
        seenPacket = serial;
        fluxAverage = packetAge = 0;
        drive = bass;
        boost = cooldown = phase = 0;
        for (int i = 0; i < MAX_BANDS; ++i) trailBaseline[i] = rd.level[i];
    }

    cooldown = fmaxf(0.0f, cooldown - dt);
    boost *= expf(-dt * 12.0f);
    packetAge += dt;
    if (serial != seenPacket && packetAge >= 0.036f) {
        float flux = 0, rawBass = 0, oldBass = 0;
        for (int i = 0; i < 8; ++i) {
            float value = rd.raw[i] / 255.0f;
            flux += fmaxf(0.0f, value - previousBass[i]) / 8.0f;
            rawBass += value / 8.0f;
            oldBass += previousBass[i] / 8.0f;
            previousBass[i] = value;
        }
        float threshold = fmaxf(0.035f, fluxAverage * 1.8f);
        if (packetAge < 0.25f && rawBass > 0.12f && rawBass > oldBass + 0.025f &&
            flux > threshold && cooldown <= 0.0f) {
            boost = fminf(1.0f, 0.40f + (flux - threshold) * 4.0f);
            cooldown = 0.16f;
        }
        if (packetAge >= 0.25f) fluxAverage = 0;
        else fluxAverage += (flux - fluxAverage) * (1.0f - expf(-packetAge * 2.0f));
        packetAge = 0;
        seenPacket = serial;
    }

    drive += (bass - drive) * (1.0f - expf(-dt * 6.0f));
    phase = fmodf(phase + dt * 0.22f, 6.2831853f);
    const int W = gfx->width(), H = gfx->height();
    float cx = (W - 1) * 0.5f + sinf(phase) * (2.0f + mids * 4.0f);
    float cy = (H - 1) * 0.5f + cosf(phase * 2) * 2.0f;
    float speed = 0.18f + drive * 0.65f + boost * 1.60f;
    float accents[MAX_BANDS];
    const float trailSmooth = 1.0f - expf(-dt * 3.0f);
    for (int i = 0; i < MAX_BANDS; ++i) {
        trailBaseline[i] += (rd.level[i] - trailBaseline[i]) * trailSmooth;
        accents[i] = fminf(1.0f, fmaxf(0.0f, rd.level[i] - trailBaseline[i]) * 3.0f);
    }

    for (int i = 0; i < 96; ++i) {
        MusicStar& s = stars[i];
        s.z -= speed * dt;
        if (s.z <= 0.06f) { spawn(s); continue; }
        float px = cx + s.x / s.z * 44.0f;
        float py = cy + s.y / s.z * 26.0f;
        if (px < 0 || px >= W || py < 0 || py >= H) { spawn(s); continue; }
        float level = rd.level[i % MAX_BANDS];
        float depth = 1.0f - s.z;
        float accent = accents[i % MAX_BANDS];
        float light = fminf(1.0f, 0.16f + depth * 0.36f + level * 0.28f + accent * 0.10f + boost * 0.15f);
        int r, g, b;
        if (i % 32 < 10) { r = 190; g = 110; b = 255; }
        else if (i % 32 < 24) { r = 100; g = 220; b = 255; }
        else { r = 255; g = 215; b = 145; }
        r = (int)(r * light); g = (int)(g * light); b = (int)(b * light);
        float dx = px - cx, dy = py - cy;
        float distance = sqrtf(dx * dx + dy * dy);
        float length = 2.0f + depth * 1.5f + level * 1.5f + accent + boost * 12.0f;
        length = fminf(length, distance * 0.8f);
        float fraction = distance > 0.001f ? length / distance : 0.0f;
        float tx = px - dx * fraction, ty = py - dy * fraction;
        int x = (int)px, y = (int)py;
        int mx = (int)((tx + px) * 0.5f), my = (int)((ty + py) * 0.5f);
        gfxh::line(gfx, (int)tx, (int)ty, mx, my, rgb565i(r / 4, g / 4, b / 4));
        gfxh::line(gfx, mx, my, x, y, rgb565i(r / 2, g / 2, b / 2));
        float white = 0.5f + boost * 0.4f;
        gfxh::px(gfx, x, y, rgb565i(r + (int)((255 - r) * white),
                                     g + (int)((255 - g) * white),
                                     b + (int)((255 - b) * white)));
        if (depth > 0.60f && level > 0.70f) {
            gfxh::px(gfx, x - 1, y, rgb565i(r / 3, g / 3, b / 3));
            gfxh::px(gfx, x + 1, y, rgb565i(r / 3, g / 3, b / 3));
            gfxh::px(gfx, x, y - 1, rgb565i(r / 3, g / 3, b / 3));
            gfxh::px(gfx, x, y + 1, rgb565i(r / 3, g / 3, b / 3));
        }
    }
}

// ----------------- Oscilloscope (upstream style 6) -----------------
void EqualizerModule::_draw_scope(LedFB_GFX* gfx, const RenderData& rd) {
    const uint32_t serial = rd.wave_serial;
    const float dt = rd.dt;
    const bool reset = rd.reset;
    static const int TRAIL_MAX = 4;
    static uint8_t trail[TRAIL_MAX][WAVE_POINTS];
    static uint8_t previousWave[WAVE_POINTS];
    static bool trailUsed[TRAIL_MAX] = {};
    static int trailHead = 0;
    static uint32_t seenSerial = 0;
    static float trailAge = 0;
    static bool everSeen = false;
    const float TRAIL_STEP_S = 0.036f;

    const int W = gfx->width(), H = gfx->height();
    const float cy = (H - 1) * 0.5f;
    const float halfHeight = (H - 1) * 0.5f;
    const int top = (int)lroundf(cy - halfHeight);
    const int bottom = (int)lroundf(cy + halfHeight);
    const int centre = (int)lroundf(cy);

    if (reset) {
        memset(trailUsed, 0, sizeof(trailUsed));
        trailHead = 0;
        seenSerial = serial;
        everSeen = false;
        trailAge = 0;
    }
    trailAge += dt;

    if (!rd.wave_valid) {
        gfx->setTextSize(1);
        gfx->setTextColor(0xFFFF);
        gfx->setCursor(18, centre - 5);
        gfx->print("No mic data");
        return;
    }

    const uint16_t gridCol = 0x07E0;
    const uint16_t traceCol = 0xFFE0;
    const uint16_t peakCol = 0xF800;

    auto unpack = [](uint16_t c, int& r, int& g, int& b) {
        r = ((c >> 11) & 0x1f) * 255 / 31;
        g = ((c >> 5) & 0x3f) * 255 / 63;
        b = (c & 0x1f) * 255 / 31;
    };
    int gridR, gridG, gridB, trR, trG, trB, pkR, pkG, pkB;
    unpack(gridCol, gridR, gridG, gridB);
    unpack(traceCol, trR, trG, trB);
    unpack(peakCol, pkR, pkG, pkB);

    if (_scope_grid) {
        uint16_t grid = rgb565i(gridR / 5, gridG / 5, gridB / 5);
        uint16_t axis = rgb565i(gridR / 3, gridG / 3, gridB / 3);
        for (int x = 16; x < W; x += 16)
            for (int y = top; y <= bottom; y += 2) gfxh::px(gfx, x, y, grid);
        for (int step = -2; step <= 2; ++step) {
            if (step == 0) continue;
            int y = centre + (int)lroundf(step * halfHeight / 2.5f);
            for (int x = 0; x < W; x += 2) gfxh::px(gfx, x, y, grid);
        }
        for (int x = 0; x < W; ++x) gfxh::px(gfx, x, centre, axis);
        for (int x = 4; x < W; x += 4) {
            gfxh::px(gfx, x, centre - 1, axis);
            gfxh::px(gfx, x, centre + 1, axis);
        }
    }

    const int depth = _scope_trail > TRAIL_MAX ? 3 : _scope_trail;
    if (serial != seenSerial || !everSeen) {
        if (everSeen && depth > 0 && trailAge >= TRAIL_STEP_S) {
            trailAge = 0;
            trailHead = (trailHead + TRAIL_MAX - 1) % TRAIL_MAX;
            memcpy(trail[trailHead], previousWave, WAVE_POINTS);
            trailUsed[trailHead] = true;
        }
        memcpy(previousWave, _wave, WAVE_POINTS);
        seenSerial = serial;
        everSeen = true;
    }

    const float gain = _scope_gain / 100.0f;
    auto drawTrace = [&](const uint8_t* wave, float light) {
        int prevX = 0, prevY = 0;
        for (int i = 0; i < WAVE_POINTS; ++i) {
            float deflect = (wave[i] - 128) / 128.0f * gain;
            deflect = clampf(deflect, -1.0f, 1.0f);
            float yy = cy - deflect * halfHeight;
            int y = (int)lroundf(yy);
            float hot = _scope_flat ? 0.0f : fabsf(deflect);
            uint16_t color = rgb565i((int)((trR + (pkR - trR) * hot) * light),
                                     (int)((trG + (pkG - trG) * hot) * light),
                                     (int)((trB + (pkB - trB) * hot) * light));
            int x = (i * W) / WAVE_POINTS;
            int xNext = ((i + 1) * W) / WAVE_POINTS;
            if (_scope_fill) {
                uint16_t body = rgb565i((int)((trR + (pkR - trR) * hot) * light * 0.45f),
                                        (int)((trG + (pkG - trG) * hot) * light * 0.45f),
                                        (int)((trB + (pkB - trB) * hot) * light * 0.45f));
                if (y != centre) {
                    int y0 = std::min(y, centre), y1 = std::max(y, centre);
                    gfxh::fillRect(gfx, x, y0, std::max(1, xNext - x), y1 - y0 + 1, body);
                }
            }
            if (i > 0) gfxh::line(gfx, prevX, prevY, x, y, color);
            else gfxh::px(gfx, x, y, color);
            prevX = x; prevY = y;
        }
    };

    for (int age = depth - 1; age >= 0; --age) {
        int slot = (trailHead + age) % TRAIL_MAX;
        if (!trailUsed[slot]) continue;
        drawTrace(trail[slot], 0.38f - age * 0.10f);
    }
    drawTrace(_wave, 1.0f);
}

void EqualizerModule::_draw(LedFB_GFX* gfx) {
    if (!gfx) return;

    const uint32_t now = millis();
    {
        std::lock_guard<std::mutex> lock(_mtx);
        memcpy(_rd.level, _level, sizeof(_level));
        memcpy(_rd.peak, _peak_level, sizeof(_peak_level));
        memcpy(_rd.raw, _raw, sizeof(_raw));
        memcpy(_rd.wave, _wave, sizeof(_wave));
        _rd.raw_serial = _raw_serial;
        _rd.wave_serial = _wave_serial;
        _rd.wave_valid = _wave_valid;
        _rd.style = _style;

        uint32_t dt_ms = now - _last_frame_ms;
        float dt = dt_ms / 1000.0f;
        if (dt > 0.1f) dt = 0.1f;
        if (dt < 0.0f) dt = 0.0f;
        _rd.dt = dt;
        _rd.reset = _viz_reset || (_style != _last_style) || (dt_ms > 250);
        _last_frame_ms = now;
        _viz_reset = false;
        _last_style = _style;
    }

    switch (_rd.style) {
        case 0:
            _draw_classic(gfx, _rd);
            break;
        case 1:
            gfx->fillScreen(0);
            _draw_neon(gfx, _rd);
            break;
        case 2:
            gfx->fillScreen(0);
            _draw_waterfall(gfx, _rd);
            break;
        case 3:
            gfx->fillScreen(0);
            _draw_stage(gfx, _rd);
            break;
        case 5:
            gfx->fillScreen(0);
            _draw_starfield(gfx, _rd);
            break;
        case 6:
            gfx->fillScreen(0);
            _draw_scope(gfx, _rd);
            break;
        default:
            _draw_classic(gfx, _rd);
            break;
    }
}
