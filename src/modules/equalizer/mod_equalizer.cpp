#include "mod_equalizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "log.h"

EqualizerModule::EqualizerModule() : GenericModule(T_equalizer, true) {
}

EqualizerModule::~EqualizerModule() {
    stop();
}

void EqualizerModule::_ensure_bg() {
    if (_bg && _bg_w == _w && _bg_h == _h) return;

    auto bg = std::make_unique<Arduino_Canvas_Mono>(_w, _h, nullptr);
    if (!bg->begin() || !bg->getFramebuffer()) {
        LOGE(T_equalizer, println, "background canvas allocation failed");
        _bg.reset();
        _bg_w = 0;
        _bg_h = 0;
        return;
    }
    _bg = std::move(bg);
    _bg_w = _w;
    _bg_h = _h;
}

void EqualizerModule::load_cfg(JsonVariantConst cfg) {
    bool pins_changed = false;
    {
        std::lock_guard<std::mutex> lock(_mtx);

        const uint8_t input = (uint8_t)(cfg["input"] | _input);
        const uint8_t adc_pin = (uint8_t)(cfg["adc_pin"] | _adc_pin);
        if (input != _input || adc_pin != _adc_pin) pins_changed = true;
        _input = input ? 1 : 0;
        _adc_pin = (adc_pin >= 1 && adc_pin <= 2) ? adc_pin : 1;

        const int16_t bck = (int16_t)(cfg["bck"] | _pin_bck);
        const int16_t ws = (int16_t)(cfg["ws"] | _pin_ws);
        const int16_t sd = (int16_t)(cfg["sd"] | _pin_sd);
        if (bck != _pin_bck || ws != _pin_ws || sd != _pin_sd) pins_changed = true;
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
        _color = (uint16_t)(cfg["color"] | _color);

        for (int i = 0; i < MAX_BANDS; ++i) {
            _level[i] = 0;
            _peak_level[i] = 0;
        }
        _ensure_bg();
    }

    if (pins_changed && _task) {
        stop();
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
    cfg["x"] = _x;
    cfg["y"] = _y;
    cfg["width"] = _w;
    cfg["height"] = _h;
    cfg["gap"] = _gap;
    cfg["alpha"] = _alpha;
    cfg["color"] = _color;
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
    return true;
}

void EqualizerModule::_deinit_i2s() {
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
    return true;
}

void EqualizerModule::_deinit_adc() {
    if (!_adc) return;
    adc_continuous_stop(_adc);
    adc_continuous_deinit(_adc);
    _adc = nullptr;
}

void EqualizerModule::_process(const float* samples, size_t n) {
    static float s_fft_real[FFT_SAMPLES];
    static float s_fft_imag[FFT_SAMPLES];
    n = std::min(n, (size_t)FFT_SAMPLES);

    double mean = 0;
    for (size_t i = 0; i < n; ++i)
        mean += samples[i];
    mean /= (n ? n : 1);

    for (int i = 0; i < FFT_SAMPLES; ++i) {
        s_fft_real[i] = ((size_t)i < n) ? (float)(samples[i] - mean) : 0;
        s_fft_imag[i] = 0;
    }

    static ArduinoFFT<float> fft(s_fft_real, s_fft_imag, FFT_SAMPLES, 16000.0f);
    fft.windowing(FFTWindow::Hann, FFTDirection::Forward);
    fft.compute(FFTDirection::Forward);
    fft.complexToMagnitude();

    const float bin_hz = 16000.0f / FFT_SAMPLES;
    const float fmin = 60.0f;
    const float fmax = 7500.0f;
    const float ratio = fmax / fmin;

    std::lock_guard<std::mutex> lock(_mtx);
    const float gain = _gain / 8.0f;
    const float release = 0.55f + 0.04f * _decay;

    for (int b = 0; b < _bands; ++b) {
        const float f0 = fmin * powf(ratio, (float)b / _bands);
        const float f1 = fmin * powf(ratio, (float)(b + 1) / _bands);
        int i0 = std::max(1, (int)(f0 / bin_hz));
        int i1 = std::min(FFT_SAMPLES / 2 - 1, (int)(f1 / bin_hz));
        if (i1 < i0) i1 = i0;

        float mag = 0;
        for (int i = i0; i <= i1; ++i) mag += s_fft_real[i];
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
    }
}

void EqualizerModule::_run_task() {
    static float samples[FFT_SAMPLES];
    while (_run) {
        if (_input == 1) {
            uint32_t ret = 0;
            esp_err_t err = adc_continuous_read(_adc, _adc_buf, sizeof(_adc_buf), &ret, 1000);
            if (err != ESP_OK || ret < 4) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            const uint32_t frames = ret / 4;
            auto* p = reinterpret_cast<adc_digi_output_data_t*>(_adc_buf);
            size_t n = 0;
            for (uint32_t i = 0; i < frames && n < FFT_SAMPLES; ++i) {
                if (p[i].type2.unit == 0 && p[i].type2.channel == (uint32_t)(_adc_pin - 1))
                    samples[n++] = ((int)p[i].type2.data - 2048) / 2048.0f;
            }
            if (n) _process(samples, n);
        } else {
            size_t bytes = 0;
            esp_err_t err = i2s_channel_read(_rx, _i2s_buf, sizeof(_i2s_buf), &bytes, 1000);
            if (err != ESP_OK || bytes < 4) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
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

    _ensure_bg();
    if (!_attached) {
        _cb.id = (uint32_t)(uintptr_t)this;
        _cb.callback = [this](LedFB_GFX* gfx) { _draw(gfx); };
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
    LOGI(T_equalizer, println, "equalizer overlay attached");
    #endif
}

void EqualizerModule::stop() {
    _run = false;
    for (int i = 0; i < 20 && _task; ++i)
        vTaskDelay(pdMS_TO_TICKS(100));
    if (_task) {
        vTaskDelete(_task);
        _task = nullptr;
    }

    #if defined(EQUALIZER_MIC) && EQUALIZER_MIC
    _deinit_i2s();
    _deinit_adc();
    #endif

    if (_attached) {
        display.detachOverlay(_cb.id);
        _attached = false;
    }
    LOGI(T_equalizer, println, "equalizer overlay detached");
}

void EqualizerModule::_draw(LedFB_GFX* gfx) {
    if (!gfx) return;

    std::lock_guard<std::mutex> lock(_mtx);
    if (!_bg || !_bg->getFramebuffer()) return;

    _bg->fillScreen(0);
    gfx->drawBitmap_bgfade(_x, _y, _bg->getFramebuffer(), _w, _h, _color, _alpha);

    const int bands = _bands;
    int gap = _gap;
    int bw = (_w - (bands - 1) * gap) / bands;
    if (bw < 1) {
        bw = 1;
        gap = 0;
    }

    for (int b = 0; b < bands; ++b) {
        const int x = _x + b * (bw + gap);
        if (x >= _x + (int)_w) break;
        const int draw_w = std::min(bw, _x + (int)_w - x);

        int bh = (int)(_level[b] * _h);
        if (bh > 0)
            gfx->fillRect(x, _y + _h - bh, draw_w, bh, _color);

        if (_peak) {
            int ph = (int)(_peak_level[b] * _h);
            if (ph > 0)
                gfx->fillRect(x, _y + _h - ph, draw_w, 1, 0xFFFF);
        }
    }
}
