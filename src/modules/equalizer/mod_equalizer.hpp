#pragma once

#include <memory>
#include <mutex>

#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "canvas/Arduino_Canvas_Mono.h"

#if defined(EQUALIZER_MIC) && EQUALIZER_MIC
#include <arduinoFFT.h>
#include <driver/i2s_std.h>
#include <esp_adc/adc_continuous.h>
#endif

/**
 * @brief Graphic equalizer module for an I2S microphone (INMP441/ICS-43434).
 *
 * The module samples the microphone with the ESP-IDF I2S standard driver,
 * computes a 512-point FFT and renders logarithmic bands as an overlay.
 * The I2S/FFT part is enabled only in the 16 MB build; the 4 MB build gets a
 * harmless stub so the UI stays consistent.
 */
class EqualizerModule : public GenericModule {
    static constexpr int MAX_BANDS = 32;
    static constexpr int FFT_SAMPLES = 512;

    // configuration
    uint8_t _input{1};          // 0 = I2S digital mic, 1 = ADC analog mic
    uint8_t _adc_pin{1};        // GPIO1 = ADC1_CH0, GPIO2 = ADC1_CH1
    int16_t _pin_bck{18};
    int16_t _pin_ws{17};
    int16_t _pin_sd{21};
    uint8_t _bands{16};
    uint8_t _gain{8};
    uint8_t _decay{6};
    bool _peak{true};
    int16_t _x{0};
    int16_t _y{38};
    uint16_t _w{128};
    uint16_t _h{24};
    uint8_t _gap{1};
    uint8_t _alpha{180};
    uint16_t _color{0x07E0};

    // rendered band levels (0..1), protected by _mtx
    mutable std::mutex _mtx;
    float _level[MAX_BANDS]{};
    float _peak_level[MAX_BANDS]{};

    // overlay
    overlay_cb_t _cb{};
    bool _attached{false};
    std::unique_ptr<Arduino_Canvas_Mono> _bg;
    uint16_t _bg_w{0};
    uint16_t _bg_h{0};

    // microphone task
    TaskHandle_t _task{nullptr};
    volatile bool _run{false};

#if defined(EQUALIZER_MIC) && EQUALIZER_MIC
    i2s_chan_handle_t _rx{nullptr};
    int32_t _i2s_buf[FFT_SAMPLES]{};
    adc_continuous_handle_t _adc{nullptr};
    uint8_t _adc_buf[FFT_SAMPLES * 4]{};
#endif

    void _run_task();
    bool _init_i2s();
    void _deinit_i2s();
    bool _init_adc();
    void _deinit_adc();
    void _process(const float* samples, size_t n);
    void _draw(LedFB_GFX* gfx);
    void _ensure_bg();
    static void _task_entry(void* arg);

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    EqualizerModule();
    ~EqualizerModule() override;

    void start() override;
    void stop() override;
};
