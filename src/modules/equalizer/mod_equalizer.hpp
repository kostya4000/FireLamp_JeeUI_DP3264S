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
 * @brief Graphic equalizer / spectrum overlay for an I2S or ADC microphone.
 *
 * Microphone sampling, FFT and rendering styles are adapted from
 * AnimatedPixelClock v2.4.2 (https://github.com/Keralots/AnimatedPixelClock,
 * MIT License). Style 0 is the classic 32-band three-zone EQ; styles 1..6
 * are the full-screen visualizer styles from that project, driven by the
 * local microphone instead of the PC companion stream.
 */
class EqualizerModule : public GenericModule {
    static constexpr int MAX_BANDS = 32;
    static constexpr int FFT_SAMPLES = 512;
    static constexpr int WAVE_POINTS = 128;

    // configuration
    uint8_t _input{1};          // 0 = I2S digital mic, 1 = ADC analog mic
    uint8_t _adc_pin{1};        // GPIO1 = ADC1_CH0, GPIO2 = ADC1_CH1
    int16_t _pin_bck{18};
    int16_t _pin_ws{17};
    int16_t _pin_sd{21};
    uint8_t _bands{32};
    uint8_t _gain{8};
    uint8_t _decay{6};
    bool _peak{true};
    int16_t _x{0};
    int16_t _y{38};
    uint16_t _w{128};
    uint16_t _h{24};
    uint8_t _gap{1};
    uint8_t _alpha{180};

    // Visualizer style (IDs follow AnimatedPixelClock: 0,1,2,3,5,6)
    uint8_t _style{0};
    uint16_t _color_low{0x07E0};   // classic EQ bottom zone (green)
    uint16_t _color_mid{0xFFE0};   // classic EQ middle zone (yellow)
    uint16_t _color_peak{0xF800};  // classic EQ top zone + peak (red)
    bool _scope_grid{true};
    bool _scope_fill{false};
    bool _scope_flat{false};
    uint8_t _scope_trail{3};
    uint8_t _scope_gain{100};

    // rendered band levels (0..1), protected by _mtx
    mutable std::mutex _mtx;
    float _level[MAX_BANDS]{};
    float _peak_level[MAX_BANDS]{};
    uint8_t _raw[MAX_BANDS]{};
    uint32_t _raw_serial{0};
    uint8_t _wave[WAVE_POINTS]{};
    uint32_t _wave_serial{0};
    bool _wave_valid{false};
    bool _viz_reset{true};
    uint32_t _last_frame_ms{0};
    uint8_t _last_style{255};

    // Snapshot copied under _mtx at the start of a frame, then rendered
    // without holding the lock so the microphone task never misses a draw
    // callback and the renderer never stalls audio processing.
    struct RenderData {
        float level[MAX_BANDS]{};
        float peak[MAX_BANDS]{};
        uint8_t raw[MAX_BANDS]{};
        uint8_t wave[WAVE_POINTS]{};
        uint32_t raw_serial{0};
        uint32_t wave_serial{0};
        bool wave_valid{false};
        bool reset{true};
        float dt{0};
        uint8_t style{0};
    };
    RenderData _rd;

    // overlay
    overlay_cb_t _cb{};
    bool _attached{false};

    // microphone task
    TaskHandle_t _task{nullptr};
    volatile bool _run{false};

#if defined(EQUALIZER_MIC) && EQUALIZER_MIC
    i2s_chan_handle_t _rx{nullptr};
    int32_t _i2s_buf[FFT_SAMPLES]{};
    adc_continuous_handle_t _adc{nullptr};
    uint8_t _adc_buf[FFT_SAMPLES * 4]{};
    // DSP scratch buffers are allocated only while the equalizer is running
    // (freed in stop()), keeping ~6 KiB of .bss free for Wi-Fi/heap at boot.
    float *_fft_real{nullptr}, *_fft_imag{nullptr}, *_samples{nullptr};
    std::unique_ptr<ArduinoFFT<float>> _fft;
    // Cached input configuration used to build the currently open handles.
    int16_t _init_bck{-1}, _init_ws{-1}, _init_sd{-1};
    uint8_t _init_adc_pin{0};
#endif

    void _run_task();
    bool _init_i2s();
    void _deinit_i2s();
    bool _init_adc();
    void _deinit_adc();
    void _process(const float* samples, size_t n);
    void _draw(LedFB_GFX* gfx);
    void _draw_classic(LedFB_GFX* gfx, const RenderData& rd);
    void _draw_neon(LedFB_GFX* gfx, const RenderData& rd);
    void _draw_waterfall(LedFB_GFX* gfx, const RenderData& rd);
    void _draw_stage(LedFB_GFX* gfx, const RenderData& rd);
    void _draw_starfield(LedFB_GFX* gfx, const RenderData& rd);
    void _draw_scope(LedFB_GFX* gfx, const RenderData& rd);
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
