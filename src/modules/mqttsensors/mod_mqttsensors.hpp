#pragma once

#include <memory>
#include <mutex>

#include "modules/mod_manager.hpp"
#include "display.hpp"
#include "canvas/Arduino_Canvas_Mono.h"

/**
 * @brief Overlay module that displays up to 4 MQTT sensor values from Home Assistant.
 *
 * The module subscribes to the configured state topics and renders lines like
 * "Living room: 21.5 °C". Values can come as plain numbers or as JSON with
 * "value"/"state" keys.
 */
class MqttSensorsModule : public GenericModule {
    static constexpr size_t NSENS = 4;

    struct Sensor {
        String topic;
        String label;
        String unit;
        uint8_t icon{0};
        uint8_t dec{1};
        String value;
        bool has_value{false};
    };

    Sensor _s[NSENS];

    int16_t _x{0}, _y{0};
    uint8_t _layout{0};      // 0 = one sensor per line, 1 = all in one line
    uint8_t _line_h{10};
    uint8_t _font{0};
    uint8_t _alpha{128};
    uint16_t _color{0xFFFF};

    std::unique_ptr<Arduino_Canvas_Mono> _mask;
    overlay_cb_t _cb{};
    bool _attached{false};
    std::mutex _mtx;

    void _draw(LedFB_GFX* gfx);
    void _draw_one_line(LedFB_GFX* gfx);
    String _sensor_text(size_t idx) const;
    uint8_t _pick_font(const String& text) const;
    void _register_topics();
    void _on_value(size_t idx, const char* payload, size_t len);
    static void _format_value(String& out, const char* payload, size_t len, uint8_t dec);

protected:
    void generate_cfg(JsonVariant cfg) const override;
    void load_cfg(JsonVariantConst cfg) override;

public:
    MqttSensorsModule();
    ~MqttSensorsModule() override;

    void start() override;
    void stop() override;
};
