#include "mod_mqttsensors.hpp"

#include <ArduinoJson.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "EmbUI.h"
#include "fonts.h"
#include "mqtt_sensors.hpp"
#include "log.h"

namespace {

constexpr const char* K_X       = "x";
constexpr const char* K_Y       = "y";
constexpr const char* K_LINE_H  = "line_h";
constexpr const char* K_FONT    = "font";
constexpr const char* K_COLOR   = "color";
constexpr const char* K_ALPHA   = "alpha";

// 8x8 monochrome icons. Index 0 means "no icon".
constexpr uint8_t ICONS[][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // 0 none
    {0x18,0x3C,0x7E,0xFF,0xE7,0xE7,0xFF,0x00}, // 1 house
    {0x6C,0x6C,0xFE,0xFE,0xFE,0xFE,0xFE,0x00}, // 2 street/buildings
    {0x18,0x18,0x18,0x18,0x3C,0x7E,0x7E,0x3C}, // 3 thermometer
    {0x18,0x3C,0x7E,0x7E,0xFF,0xFF,0x7E,0x3C}, // 4 fire
    {0x18,0x3C,0x7E,0xFF,0xFF,0x7E,0x3C,0x18}, // 5 drop / humidity
    {0x18,0x5A,0x3C,0xFF,0xFF,0x3C,0x5A,0x18}, // 6 sun
    {0x00,0x3C,0x7E,0xFF,0xFF,0x7E,0x00,0x00}, // 7 cloud
    {0x00,0x66,0xFF,0x00,0xFF,0x66,0x00,0x00}, // 8 wind
    {0x3C,0x7E,0xDB,0xDB,0xFF,0x7E,0x3C,0x00}, // 9 pressure
    {0x00,0x7E,0x42,0x5A,0x5A,0x42,0x7E,0x00}, // 10 battery
    {0x3C,0x42,0x5A,0x52,0x52,0x5A,0x42,0x3C}, // 11 clock
    {0x24,0x18,0x7E,0xFF,0xFF,0x7E,0x18,0x24}, // 12 snow
    {0x00,0x3C,0x7E,0x7E,0x3C,0x18,0x08,0x00}, // 13 leaf
    {0x0C,0x18,0x30,0x7E,0x0C,0x18,0x30,0x00}, // 14 lightning
    {0x3C,0x7E,0xDB,0xFF,0x7E,0x3C,0x18,0x00}, // 15 bulb / light
    {0x00,0x7E,0x00,0x3C,0x00,0x18,0x00,0x00}, // 16 wifi
    {0x00,0x3C,0x7E,0xFF,0x00,0x24,0x24,0x00}, // 17 rain
    {0x3C,0x7E,0xFF,0xFF,0x00,0x24,0x24,0x00}, // 18 co2 / air
    {0x7E,0x42,0x5A,0x5A,0x5A,0x42,0x7E,0x00}, // 19 door
    {0x18,0x18,0x3C,0x18,0x7E,0x18,0x24,0x42}, // 20 person
};
constexpr size_t ICON_COUNT = sizeof(ICONS) / sizeof(ICONS[0]);

String _key(const char* prefix, size_t idx) {
    String k(prefix);
    k += idx;
    return k;
}

bool _has_non_ascii(const String& s) {
    for (size_t i = 0; i < s.length(); ++i)
        if ((uint8_t)s[i] >= 0x80) return true;
    return false;
}

} // namespace


MqttSensorsModule::MqttSensorsModule() : GenericModule(T_mqttsensors, true) {
}

MqttSensorsModule::~MqttSensorsModule() {
    stop();
}

void MqttSensorsModule::start() {
    if (!_attached) {
        _cb.id = (uint32_t)(uintptr_t)this;
        _cb.callback = [this](LedFB_GFX* gfx) { _draw(gfx); };
        display.attachOverlay(_cb);
        _attached = true;
    }
    _register_topics();
    LOGI(T_mqttsensors, println, "MQTT sensors overlay attached");
}

void MqttSensorsModule::stop() {
    mqtt_sensors_unregister(this);
    if (_attached) {
        display.detachOverlay(_cb.id);
        _attached = false;
    }
    LOGI(T_mqttsensors, println, "MQTT sensors overlay detached");
}

void MqttSensorsModule::_register_topics() {
    mqtt_sensors_unregister(this);
    for (size_t i = 0; i < NSENS; ++i) {
        if (_s[i].topic.length())
            mqtt_sensors_register(this, _s[i].topic.c_str(),
                [this, i](const char* payload, size_t len) { _on_value(i, payload, len); });
    }
    mqtt_sensors_resubscribe();
}

void MqttSensorsModule::load_cfg(JsonVariantConst cfg) {
    {
        std::lock_guard<std::mutex> lock(_mtx);

        _x = cfg[K_X] | 0;
        _y = cfg[K_Y] | 0;
        _line_h = cfg[K_LINE_H] | 10;
        if (_line_h < 6) _line_h = 6;
        _font = cfg[K_FONT] | 0;
        _color = cfg[K_COLOR] | 0xFFFF;
        _alpha = cfg[K_ALPHA] | 128;

        for (size_t i = 0; i < NSENS; ++i) {
            const char* topic = cfg[_key("topic", i).c_str()].as<const char*>();
            const char* label = cfg[_key("label", i).c_str()].as<const char*>();
            const char* unit  = cfg[_key("unit", i).c_str()].as<const char*>();
            _s[i].topic = topic ? topic : "";
            _s[i].label = label ? label : "";
            _s[i].unit  = unit ? unit : "";
            _s[i].icon  = cfg[_key("icon", i).c_str()] | 0;
            if (_s[i].icon >= ICON_COUNT) _s[i].icon = 0;
            _s[i].dec   = cfg[_key("dec", i).c_str()] | 1;
            if (_s[i].dec > 3) _s[i].dec = 3;
            _s[i].value = "";
            _s[i].has_value = false;
        }

        _mask = std::make_unique<Arduino_Canvas_Mono>(128, _line_h, nullptr);
        _mask->begin();
        _mask->setUTF8Print(true);
        _mask->setTextWrap(false);
    }

    _register_topics();
}

void MqttSensorsModule::generate_cfg(JsonVariant cfg) const {
    cfg[K_X] = _x;
    cfg[K_Y] = _y;
    cfg[K_LINE_H] = _line_h;
    cfg[K_FONT] = _font;
    cfg[K_COLOR] = _color;
    cfg[K_ALPHA] = _alpha;

    for (size_t i = 0; i < NSENS; ++i) {
        cfg[_key("topic", i).c_str()] = _s[i].topic;
        cfg[_key("label", i).c_str()] = _s[i].label;
        cfg[_key("unit", i).c_str()] = _s[i].unit;
        cfg[_key("icon", i).c_str()] = _s[i].icon;
        cfg[_key("dec", i).c_str()] = _s[i].dec;
    }
}

void MqttSensorsModule::_format_value(String& out, const char* payload, size_t len, uint8_t dec) {
    String s(payload, len);
    s.trim();

    // JSON payloads like {"value":21.5} or {"state":"on"}
    if (s.startsWith("{")) {
        JsonDocument doc;
        if (!deserializeJson(doc, s)) {
            JsonVariantConst v = doc["value"];
            if (v.isNull()) v = doc["state"];
            if (!v.isNull()) {
                if (v.is<const char*>()) s = v.as<const char*>();
                else if (v.is<float>()) {
                    char buf[32];
                    snprintf(buf, sizeof(buf), "%.*f", dec, v.as<float>());
                    s = buf;
                } else if (v.is<int>()) {
                    s = String(v.as<int>());
                }
            }
        }
    }

    // a JSON string payload may still have quotes
    if (s.length() >= 2 && s[0] == '"' && s[s.length() - 1] == '"')
        s = s.substring(1, s.length() - 1);

    // format plain numeric values with the configured number of decimals
    char* end = nullptr;
    double d = strtod(s.c_str(), &end);
    if (end && end != s.c_str() && *end == '\0') {
        char buf[32];
        snprintf(buf, sizeof(buf), "%.*f", dec, d);
        s = buf;
    }

    out = s;
}

void MqttSensorsModule::_on_value(size_t idx, const char* payload, size_t len) {
    if (idx >= NSENS) return;

    std::lock_guard<std::mutex> lock(_mtx);
    String v;
    _format_value(v, payload, len, _s[idx].dec);
    _s[idx].value = v.length() ? v : String("--");
    _s[idx].has_value = true;
}

void MqttSensorsModule::_draw(LedFB_GFX* gfx) {
    if (!gfx) return;

    std::lock_guard<std::mutex> lock(_mtx);
    if (!_mask) return;

    for (size_t i = 0; i < NSENS; ++i) {
        if (_s[i].topic.isEmpty()) continue;

        String line;
        if (_s[i].label.length()) {
            line += _s[i].label;
            line += ": ";
        }
        line += _s[i].has_value ? _s[i].value : String("--");
        if (_s[i].unit.length()) {
            line += ' ';
            line += _s[i].unit;
        }

        if (!line.length()) continue;

        uint8_t fi = _font;
        if (fi >= fonts.size()) fi = 0;
        // Cyrillic fallback: 0/1/2/20 are the fonts with Cyrillic glyphs
        if (_has_non_ascii(line) && !(fi == 0 || fi == 1 || fi == 2 || fi == 20))
            fi = 0;

        const bool has_icon = _s[i].icon > 0 && _s[i].icon < ICON_COUNT;

        _mask->fillScreen(0);
        _mask->setFont(fonts[fi]);
        _mask->setCursor(has_icon ? 10 : 0, _line_h - 1);
        _mask->print(line);

        const int16_t line_y = _y + (int16_t)i * _line_h;
        gfx->drawBitmap_bgfade(_x, line_y, _mask->getFramebuffer(), 128, _line_h, _color, _alpha);
        if (has_icon)
            gfx->drawBitmap(_x, line_y + (_line_h - 8) / 2, ICONS[_s[i].icon], 8, 8, _color);
    }
}
