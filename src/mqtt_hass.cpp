#include "mqtt_hass.hpp"

#include <cstring>
#include <cstdio>
#include <mutex>
#include <ArduinoJson.h>
#include "EmbUI.h"
#include "basicui.h"
#include "main.h"
#include "lamp.h"
#include "components.hpp"
#include "modules/mod_manager.hpp"
#include "char_const.h"
#include "evtloop.h"
#include "log.h"

namespace {

// MQTT action to switch effect by its firmware label (name)
constexpr const char* A_eff_set_name = "eff_set_name";

constexpr const char* MQTT_DISCOVERY_PREFIX = "homeassistant";
constexpr const char* MQTT_ONLINE = "pub_online";       // -> <prefix>pub/online
constexpr const char* MQTT_PWR = "pub_pwr";             // -> <prefix>pub/pwr
constexpr const char* MQTT_BRIGHT = "pub_bright";       // -> <prefix>pub/bright
constexpr const char* MQTT_EFF = "pub_eff";             // -> <prefix>pub/eff
constexpr const char* MQTT_EFF_NAME = "pub_effname";    // -> <prefix>pub/effname
constexpr const char* MQTT_TETRIS = "pub_tetris";       // -> <prefix>pub/tetris
constexpr const char* MQTT_ACK = "pub_ack";             // -> <prefix>pub/ack

constexpr const char* PAYLOAD_ONLINE = "online";
constexpr const char* PAYLOAD_OFFLINE = "offline";

char _will_topic[128] = {};
String _will_prefix;
bool _will_armed = false;

bool _connected = false;
uint32_t _last_check = 0;

int _last_pwr = -1;
int _last_bri = -1;
int _last_eff = -1;
int _last_tetris = -1;
int _last_bri_scale = -1;
int _last_demo = -1;
int _last_demo_rnd_order = -1;
int _last_demo_rnd_ctrls = -1;
int _last_fade = -1;
int _last_wipe = -1;
int _last_lcurve = -1;

int _last_tc_speed = -1;
int _last_tc_scale = -1;
int _last_tc_date_on = -1;
int _last_tc_style = -1;
int _last_tc_mon = -1;
int _last_tc_rgb = -1;
String _last_tc_fmt;
bool _tetris_dirty = true;
uint32_t _last_tetris_read = 0;

struct ModInfo {
    const char* label;
    const char* name;
    const char* icon;
};

static const ModInfo _mods[] = {
    {T_clock,       "Clock",        "mdi:clock-outline"},
    {T_tetrisclock, "Tetris Time",  "mdi:clock-digital"},
    {T_alrmclock,   "Alarm Clock",  "mdi:alarm"},
    {T_txtscroll,   "Text Layer",   "mdi:text"},
    {T_omnicron,    "OmniCron",     "mdi:calendar-clock"},
    {T_weather,     "Weather",      "mdi:weather-partly-cloudy"},
    {T_narodmon,    "NarodMon",     "mdi:cloud"},
    {T_sensors,     "Sensors",      "mdi:thermometer"},
    {T_nowplaying,  "Now Playing",  "mdi:music"},
    {T_equalizer,   "Equalizer",    "mdi:equalizer"},
    {T_pixelclock,  "Pixel Clock",  "mdi:clock-digital"},
};
static int _last_mod[sizeof(_mods)/sizeof(_mods[0])];

static const char* const _luma_names[] = {"binary", "linear", "cie1931", "exponent", "sine", "square"};

// ---------------------------------------------------------------------------
// Pending commands: EmbUI's MQTT parser only accepts JSON objects with a
// "data" key. HA sends simple scalar payloads, so they are parsed here and
// executed from the main loop task.
// ---------------------------------------------------------------------------

enum class CmdType : uint8_t {
    none, power, brightness, effect_name, module, eff_next, eff_prev, eff_idx,
    demo, demo_rnd_order, demo_rnd_ctrls, fade, wipe, lcurve, eff_ctrl, tetris_cfg
};

struct PendingCmd {
    CmdType type = CmdType::none;
    int32_t val = 0;
    int32_t idx = -1;
    char name[64] = {};
    char sval[64] = {};
    char action[40] = {};
};

std::mutex _cmd_mtx;
PendingCmd _cmd;
bool _cmd_ready = false;

AsyncMqttClient* _hooked_client = nullptr;


String _configured_prefix() {
    String p = embui.getConfig()["mqtt_topic"] | "";
    if (p.isEmpty()) {
        p = "EmbUI/";
        p += embui.macid();
        p += '/';
    } else {
        p.replace("$id", embui.macid());
    }
    return p;
}

void _arm_will() {
    if (!embui.mqttClient) return;

    String p = embui.mqttPrefix();
    if (!p.length()) p = _configured_prefix();
    if (_will_armed && p == _will_prefix) return;

    _will_prefix = p;
    String t = p + "pub/online";
    strlcpy(_will_topic, t.c_str(), sizeof(_will_topic));
    embui.mqttClient->setWill(_will_topic, 0, true, PAYLOAD_OFFLINE, strlen(PAYLOAD_OFFLINE));
    _will_armed = true;
    LOGD(T_Main, printf, "MQTT: Last Will topic %s\n", _will_topic);
}

void _publish_json(const String& topic, JsonDocument& doc) {
    if (!embui.mqttAvailable()) return;
    String payload;
    serializeJson(doc, payload);
    embui.mqttClient->publish(topic.c_str(), 0, true, payload.c_str(), payload.length());
}

void _add_device(JsonObject o, const String& uid) {
    JsonObject dev = o["dev"].to<JsonObject>();
    JsonArray ids = dev["ids"].to<JsonArray>();
    ids.add(uid);
    dev["name"] = embui.hostname();
    dev["mf"] = "FireLamp_JeeUI";
    dev["mdl"] = "FireLamp DP3264S 128x64";
    dev["sw"] = LAMPFW_VERSION_STRING;
    dev["cu"] = String("http://") + embui.hostname();
}

void _publish_switch(const String& prefix, const String& uid, const char* object_id,
                     const char* name, const String& cmd, const String& stat, const char* icon) {
    JsonDocument doc;
    JsonObject o = doc.to<JsonObject>();
    o["~"] = prefix;
    o["name"] = name;
    o["uniq_id"] = uid + "_" + object_id;
    o["avty_t"] = "~pub/online";
    o["pl_avail"] = PAYLOAD_ONLINE;
    o["pl_not_avail"] = PAYLOAD_OFFLINE;
    o["cmd_t"] = cmd;
    o["stat_t"] = stat;
    o["pl_on"] = "1";
    o["pl_off"] = "0";
    if (icon) o["ic"] = icon;
    _add_device(o, uid);
    _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/switch/" + uid + "_" + object_id + "/config", doc);
}

void _publish_number(const String& prefix, const String& uid, const char* object_id, const char* name,
                     const String& cmd, const String& stat, int min, int max, int step, const char* icon) {
    JsonDocument doc;
    JsonObject o = doc.to<JsonObject>();
    o["~"] = prefix;
    o["name"] = name;
    o["uniq_id"] = uid + "_" + object_id;
    o["avty_t"] = "~pub/online";
    o["pl_avail"] = PAYLOAD_ONLINE;
    o["pl_not_avail"] = PAYLOAD_OFFLINE;
    o["cmd_t"] = cmd;
    o["stat_t"] = stat;
    o["min"] = min;
    o["max"] = max;
    o["step"] = step;
    o["mode"] = "slider";
    if (icon) o["ic"] = icon;
    _add_device(o, uid);
    _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/number/" + uid + "_" + object_id + "/config", doc);
}

void _publish_select(const String& prefix, const String& uid, const char* object_id, const char* name,
                     const String& cmd, const String& stat, const char* const* options, size_t n, const char* icon) {
    JsonDocument doc;
    JsonObject o = doc.to<JsonObject>();
    o["~"] = prefix;
    o["name"] = name;
    o["uniq_id"] = uid + "_" + object_id;
    o["avty_t"] = "~pub/online";
    o["pl_avail"] = PAYLOAD_ONLINE;
    o["pl_not_avail"] = PAYLOAD_OFFLINE;
    o["cmd_t"] = cmd;
    o["stat_t"] = stat;
    JsonArray arr = o["options"].to<JsonArray>();
    for (size_t i = 0; i < n; ++i) arr.add(options[i]);
    if (icon) o["ic"] = icon;
    _add_device(o, uid);
    _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/select/" + uid + "_" + object_id + "/config", doc);
}

void _publish_text(const String& prefix, const String& uid, const char* object_id, const char* name,
                   const String& cmd, const String& stat, size_t maxlen, const char* icon) {
    JsonDocument doc;
    JsonObject o = doc.to<JsonObject>();
    o["~"] = prefix;
    o["name"] = name;
    o["uniq_id"] = uid + "_" + object_id;
    o["avty_t"] = "~pub/online";
    o["pl_avail"] = PAYLOAD_ONLINE;
    o["pl_not_avail"] = PAYLOAD_OFFLINE;
    o["cmd_t"] = cmd;
    o["stat_t"] = stat;
    o["max"] = maxlen;
    if (icon) o["ic"] = icon;
    _add_device(o, uid);
    _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/text/" + uid + "_" + object_id + "/config", doc);
}

void _publish_discovery() {
    if (!embui.mqttAvailable()) return;

    const String prefix = embui.mqttPrefix();
    const String uid = String("firelamp_") + embui.macid();

    // ---- light ----
    {
        JsonDocument doc;
        JsonObject o = doc.to<JsonObject>();
        o["~"] = prefix;
        o["name"] = "FireLamp";
        o["uniq_id"] = uid;
        o["avty_t"] = "~pub/online";
        o["pl_avail"] = PAYLOAD_ONLINE;
        o["pl_not_avail"] = PAYLOAD_OFFLINE;
        o["cmd_t"] = "~set/dev_pwrswitch";
        o["stat_t"] = "~pub/pwr";
        o["pl_on"] = "1";
        o["pl_off"] = "0";
        o["bri_cmd_t"] = "~set/dev_brightness";
        o["bri_stat_t"] = "~pub/bright";
        o["bri_scl"] = myLamp.getBrightnessScale();

        JsonArray effects = o["effect_list"].to<JsonArray>();
        for (auto const& i : myLamp.effwrkr.getEffectsList())
            effects.add(i.getLbl());

        if (effects.size()) {
            o["fx_cmd_t"] = "~set/eff_set_name";
            o["fx_stat_t"] = "~pub/effname";
            o["fx_val_tpl"] = "{{ value }}";
        }

        _add_device(o, uid);
        _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/light/" + uid + "/config", doc);
    }

    // ---- Tetris clock module switch ----
    {
        JsonDocument doc;
        JsonObject o = doc.to<JsonObject>();
        o["~"] = prefix;
        o["name"] = "Tetris Time";
        o["uniq_id"] = uid + "_tetris";
        o["avty_t"] = "~pub/online";
        o["pl_avail"] = PAYLOAD_ONLINE;
        o["pl_not_avail"] = PAYLOAD_OFFLINE;
        o["cmd_t"] = "~set/set_modstate_tetrisclock";
        o["stat_t"] = "~pub/tetris";
        o["pl_on"] = "1";
        o["pl_off"] = "0";
        o["ic"] = "mdi:clock-digital";

        _add_device(o, uid);
        _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/switch/" + uid + "_tetris/config", doc);
    }

    // ---- effect select ----
    {
        JsonDocument doc;
        JsonObject o = doc.to<JsonObject>();
        o["~"] = prefix;
        o["name"] = "FireLamp Effect";
        o["uniq_id"] = uid + "_effect";
        o["avty_t"] = "~pub/online";
        o["pl_avail"] = PAYLOAD_ONLINE;
        o["pl_not_avail"] = PAYLOAD_OFFLINE;
        o["cmd_t"] = "~set/eff_set_name";
        o["stat_t"] = "~pub/effname";

        JsonArray options = o["options"].to<JsonArray>();
        for (auto const& i : myLamp.effwrkr.getEffectsList())
            options.add(i.getLbl());

        _add_device(o, uid);
        if (options.size())
            _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/select/" + uid + "_effect/config", doc);
    }

    // ---- luma curve select ----
    {
        JsonDocument doc;
        JsonObject o = doc.to<JsonObject>();
        o["~"] = prefix;
        o["name"] = "Luma curve";
        o["uniq_id"] = uid + "_lcurve";
        o["avty_t"] = "~pub/online";
        o["pl_avail"] = PAYLOAD_ONLINE;
        o["pl_not_avail"] = PAYLOAD_OFFLINE;
        o["cmd_t"] = "~set/select_lcurve";
        o["stat_t"] = "~pub/lcurve";
        o["ic"] = "mdi:chart-curve";

        JsonArray options = o["options"].to<JsonArray>();
        for (auto const& n : _luma_names)
            options.add(n);

        _add_device(o, uid);
        _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/select/" + uid + "_lcurve/config", doc);
    }

    // ---- module switches (Tetris clock has its own switch above) ----
    for (auto const& m : _mods) {
        if (!strcmp(m.label, T_tetrisclock)) continue;
        String cmd = String("~set/set_modstate_") + m.label;
        String stat = String("~pub/mod/") + m.label;
        String obj = String("mod_") + m.label;
        _publish_switch(prefix, uid, obj.c_str(), m.name, cmd, stat, m.icon);
    }

    // ---- demo / effect transition switches ----
    _publish_switch(prefix, uid, "demo", "Demo mode",
                    "~set/demoOn", "~pub/demo", "mdi:play-box-multiple");
    _publish_switch(prefix, uid, "demo_rnd_order", "Demo random order",
                    "~set/demoRndOrder", "~pub/demo/rndorder", "mdi:shuffle-variant");
    _publish_switch(prefix, uid, "demo_rnd_ctrls", "Demo random controls",
                    "~set/demoRndCtrls", "~pub/demo/rndctrls", "mdi:dice-multiple");
    _publish_switch(prefix, uid, "fade", "Fade effects",
                    "~set/swFade", "~pub/fade", "mdi:transition");
    _publish_switch(prefix, uid, "wipe", "Clear screen on effect change",
                    "~set/swWipeScreen", "~pub/wipe", "mdi:monitor-clean");

    // ---- Tetris clock module settings ----
    _publish_number(prefix, uid, "tetris_speed", "Tetris speed",
                    "~set/tetris_speed", "~pub/tetris/speed", 1, 10, 1, "mdi:speedometer");
    _publish_number(prefix, uid, "tetris_scale", "Tetris scale",
                    "~set/tetris_scale", "~pub/tetris/scale", 0, 8, 1, "mdi:resize");

    static const char* const styles[] = {"numeric", "text", "custom"};
    _publish_select(prefix, uid, "tetris_date_style", "Tetris date format",
                    "~set/tetris_date_style", "~pub/tetris/datestyle", styles, 3, "mdi:calendar-text");

    static const char* const months[] = {"short", "full"};
    _publish_select(prefix, uid, "tetris_date_mon", "Tetris date month",
                    "~set/tetris_date_mon", "~pub/tetris/datemon", months, 2, "mdi:calendar-month");

    _publish_text(prefix, uid, "tetris_date_fmt", "Tetris date custom format",
                  "~set/tetris_date_fmt", "~pub/tetris/datefmt", 32, "mdi:format-text");

    // date visibility + color picker
    {
        JsonDocument doc;
        JsonObject o = doc.to<JsonObject>();
        o["~"] = prefix;
        o["name"] = "Tetris Date";
        o["uniq_id"] = uid + "_tetris_date";
        o["avty_t"] = "~pub/online";
        o["pl_avail"] = PAYLOAD_ONLINE;
        o["pl_not_avail"] = PAYLOAD_OFFLINE;
        o["cmd_t"] = "~set/tetris_date_on";
        o["stat_t"] = "~pub/tetris/dateon";
        o["pl_on"] = "1";
        o["pl_off"] = "0";
        o["rgb_cmd_t"] = "~set/tetris_date_rgb";
        o["rgb_stat_t"] = "~pub/tetris/datergb";
        o["ic"] = "mdi:calendar";
        _add_device(o, uid);
        _publish_json(String(MQTT_DISCOVERY_PREFIX) + "/light/" + uid + "_tetris_date/config", doc);
    }
}

void _publish_tetris_cfg(bool force) {
    const uint32_t now = millis();
    if (!force && !_tetris_dirty && (uint32_t)(now - _last_tetris_read) < 2000) return;
    _last_tetris_read = now;
    _tetris_dirty = false;

    JsonDocument doc;
    embuifs::deserializeFile(doc, T_mod_mgr_cfg);
    JsonObject cfg = doc[T_tetrisclock];
    if (cfg.isNull()) return;

    const int speed = cfg["speed"] | 5;
    const int scale = cfg["scale"] | 0;
    const int date_on = (cfg["date_on"] | false) ? 1 : 0;
    const int style = cfg["date_style"] | 0;
    const int mon = (cfg["date_mon"] | 1) ? 1 : 0;
    const uint16_t color = cfg["date_color"] | 0xFFFF;
    const char* fmt = cfg["date_fmt"] | "%d.%m.%Y";

    if (force || speed != _last_tc_speed) {
        embui.publish("pub/tetris/speed", speed, true);
        _last_tc_speed = speed;
    }
    if (force || scale != _last_tc_scale) {
        embui.publish("pub/tetris/scale", scale, true);
        _last_tc_scale = scale;
    }
    if (force || date_on != _last_tc_date_on) {
        embui.publish("pub/tetris/dateon", date_on ? "1" : "0", true);
        _last_tc_date_on = date_on;
    }
    if (force || style != _last_tc_style) {
        const char* s = (style == 1) ? "text" : (style == 2) ? "custom" : "numeric";
        embui.publish("pub/tetris/datestyle", s, true);
        _last_tc_style = style;
    }
    if (force || mon != _last_tc_mon) {
        embui.publish("pub/tetris/datemon", mon ? "full" : "short", true);
        _last_tc_mon = mon;
    }
    if (force || (int)color != _last_tc_rgb) {
        const int r = ((color >> 11) & 0x1F) * 255 / 31;
        const int g = ((color >> 5) & 0x3F) * 255 / 63;
        const int b = (color & 0x1F) * 255 / 31;
        String rgb = String(r) + "," + g + "," + b;
        embui.publish("pub/tetris/datergb", rgb.c_str(), true);
        _last_tc_rgb = color;
    }
    if (force || _last_tc_fmt != fmt) {
        embui.publish("pub/tetris/datefmt", fmt, true);
        _last_tc_fmt = fmt;
    }
}

void _pub_bool(bool force, bool v, int& last, const char* topic) {
    if (force || (int)v != last) {
        embui.publish(topic, v ? "1" : "0", true);
        last = v;
    }
}

void _publish_state(bool force) {
    const int bri_scale = myLamp.getBrightnessScale();
    if (bri_scale != _last_bri_scale) {
        _last_bri_scale = bri_scale;
        // brightness_scale changed -> refresh discovery so HA uses the same gradation
        _publish_discovery();
        force = true;
    }

    const bool pwr = myLamp.getPwr();
    const int bri = myLamp.getBrightness();
    const int eff = static_cast<int>(myLamp.effwrkr.getCurrentEffectNumber());
    const int tetris = zookeeper.getModuleStatus(T_tetrisclock) ? 1 : 0;

    if (force || pwr != _last_pwr) {
        embui.publish(MQTT_PWR, pwr ? "1" : "0", true);
        _last_pwr = pwr;
    }

    if (force || bri != _last_bri) {
        embui.publish(MQTT_BRIGHT, bri, true);
        _last_bri = bri;
    }

    if (force || eff != _last_eff) {
        embui.publish(MQTT_EFF, eff, true);
        embui.publish(MQTT_EFF_NAME, EffectsListItem_t::getLbl(static_cast<effect_t>(eff)), true);
        _last_eff = eff;
    }

    if (force || tetris != _last_tetris) {
        embui.publish(MQTT_TETRIS, tetris ? "1" : "0", true);
        _last_tetris = tetris;
    }

    // other modules (Tetris clock is published separately above)
    for (size_t i = 0; i < sizeof(_mods)/sizeof(_mods[0]); ++i) {
        if (!strcmp(_mods[i].label, T_tetrisclock)) continue;
        const int st = zookeeper.getModuleStatus(_mods[i].label) ? 1 : 0;
        if (force || st != _last_mod[i]) {
            String topic = String("pub/mod/") + _mods[i].label;
            embui.publish(topic.c_str(), st ? "1" : "0", true);
            _last_mod[i] = st;
        }
    }

    _pub_bool(force, myLamp.getDemoMode(), _last_demo, "pub/demo");
    _pub_bool(force, myLamp.getDemoRndSwitch(), _last_demo_rnd_order, "pub/demo/rndorder");
    _pub_bool(force, myLamp.getDemoRndEffControls(), _last_demo_rnd_ctrls, "pub/demo/rndctrls");
    _pub_bool(force, myLamp.getFaderFlag(), _last_fade, "pub/fade");
    _pub_bool(force, myLamp.getClearingFlag(), _last_wipe, "pub/wipe");

    const int lcurve = static_cast<int>(myLamp.getLumaCurve());
    if (force || lcurve != _last_lcurve) {
        if (lcurve >= 0 && lcurve < (int)(sizeof(_luma_names)/sizeof(_luma_names[0])))
            embui.publish("pub/lcurve", _luma_names[lcurve], true);
        _last_lcurve = lcurve;
    }

    _publish_tetris_cfg(force);
}

bool _switch_effect_by_name(const char* name) {
    if (!name || !*name) return false;
    for (auto const& i : myLamp.effwrkr.getEffectsList()) {
        if (!strcmp(i.getLbl(), name)) {
            LOGI(T_Main, printf, "MQTT: switch effect to '%s'\n", name);
            myLamp.switcheffect(effswitch_t::num, i.eid);
            return true;
        }
    }
    LOGW(T_Main, printf, "MQTT: unknown effect '%s'\n", name);
    return false;
}

void _eff_set_name_cb(Interface * /*interf*/, JsonVariantConst data, const char* /*action*/) {
    if (!data.is<const char*>()) return;
    _switch_effect_by_name(data.as<const char*>());
}

// ---------------------------------------------------------------------------
// Raw MQTT command parsing (scalar payloads)
// ---------------------------------------------------------------------------

bool _as_bool(const JsonVariantConst& v, bool& out) {
    if (v.is<bool>()) { out = v.as<bool>(); return true; }
    if (v.is<int>()) { out = v.as<int>() != 0; return true; }
    if (v.is<const char*>()) {
        String s(v.as<const char*>());
        s.toLowerCase();
        if (s == "1" || s == "on" || s == "true") { out = true; return true; }
        if (s == "0" || s == "off" || s == "false") { out = false; return true; }
    }
    return false;
}

void _queue_cmd(CmdType type, int32_t val = 0, const char* name = nullptr, const char* action = nullptr, int32_t idx = -1) {
    std::lock_guard<std::mutex> lock(_cmd_mtx);
    _cmd.type = type;
    _cmd.val = val;
    _cmd.idx = idx;
    if (name)
        strlcpy(_cmd.name, name, sizeof(_cmd.name));
    else
        _cmd.name[0] = 0;
    if (action)
        strlcpy(_cmd.action, action, sizeof(_cmd.action));
    else
        _cmd.action[0] = 0;
    _cmd.sval[0] = 0;
    _cmd_ready = true;
}

void _queue_tetris(const char* key, const char* value) {
    std::lock_guard<std::mutex> lock(_cmd_mtx);
    _cmd.type = CmdType::tetris_cfg;
    _cmd.val = 0;
    _cmd.idx = -1;
    strlcpy(_cmd.name, key, sizeof(_cmd.name));
    strlcpy(_cmd.sval, value ? value : "", sizeof(_cmd.sval));
    strlcpy(_cmd.action, key, sizeof(_cmd.action));
    _cmd_ready = true;
}

void _mqtt_on_message(char* topic, char* payload, AsyncMqttClientMessageProperties /*properties*/,
                      size_t len, size_t index, size_t total) {
    if (index || len != total || !payload || !topic) return;

    String p = embui.mqttPrefix();
    if (!p.length()) return;
    String t(topic);
    if (!t.startsWith(p + "set/")) return;

    String act = t.substring(p.length() + 4);
    act.replace('/', '_');

    // JSON objects are handled by EmbUI itself ({"data": ...})
    size_t i = 0;
    while (i < len && isspace((unsigned char)payload[i])) ++i;
    if (i < len && payload[i] == '{') return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload, len);
    if (err) {
        // bare string payload, e.g. effect name or ON/OFF
        String s(payload, len);
        s.trim();
        doc.set(s.c_str());
    }
    JsonVariantConst v = doc.as<JsonVariantConst>();

    bool on;
    if (act == "dev_pwrswitch") {
        if (_as_bool(v, on)) _queue_cmd(CmdType::power, on ? 1 : 0, nullptr, act.c_str());
    } else if (act == "dev_brightness") {
        int b = -1;
        if (v.is<int>()) b = v.as<int>();
        else if (v.is<const char*>()) b = atoi(v.as<const char*>());
        if (b >= 0) _queue_cmd(CmdType::brightness,
                               constrain(b, 0, (int)myLamp.getBrightnessScale()), nullptr, act.c_str());
    } else if (act == "eff_set_name") {
        if (v.is<const char*>()) _queue_cmd(CmdType::effect_name, 0, v.as<const char*>(), act.c_str());
    } else if (act.startsWith("set_modstate_")) {
        if (_as_bool(v, on)) _queue_cmd(CmdType::module, on ? 1 : 0, act.c_str() + 13, act.c_str());
    } else if (act == "demoOn") {
        if (_as_bool(v, on)) _queue_cmd(CmdType::demo, on ? 1 : 0, nullptr, act.c_str());
    } else if (act == "demoRndOrder") {
        if (_as_bool(v, on)) _queue_cmd(CmdType::demo_rnd_order, on ? 1 : 0, nullptr, act.c_str());
    } else if (act == "demoRndCtrls") {
        if (_as_bool(v, on)) _queue_cmd(CmdType::demo_rnd_ctrls, on ? 1 : 0, nullptr, act.c_str());
    } else if (act == "swFade") {
        if (_as_bool(v, on)) _queue_cmd(CmdType::fade, on ? 1 : 0, nullptr, act.c_str());
    } else if (act == "swWipeScreen") {
        if (_as_bool(v, on)) _queue_cmd(CmdType::wipe, on ? 1 : 0, nullptr, act.c_str());
    } else if (act == "select_lcurve" || act == "dev_lcurve") {
        int c = -1;
        if (v.is<int>()) {
            c = v.as<int>();
        } else if (v.is<const char*>()) {
            const char* n = v.as<const char*>();
            for (size_t k = 0; k < sizeof(_luma_names)/sizeof(_luma_names[0]); ++k)
                if (!strcmp(n, _luma_names[k])) { c = k; break; }
        }
        if (c >= 0 && c < (int)(sizeof(_luma_names)/sizeof(_luma_names[0])))
            _queue_cmd(CmdType::lcurve, c, nullptr, act.c_str());
    } else if (act == "tetris_speed") {
        if (v.is<int>()) {
            String s(constrain(v.as<int>(), 1, 10));
            _queue_tetris("speed", s.c_str());
        }
    } else if (act == "tetris_scale") {
        if (v.is<int>()) {
            String s(constrain(v.as<int>(), 0, 8));
            _queue_tetris("scale", s.c_str());
        }
    } else if (act == "tetris_date_on") {
        if (_as_bool(v, on)) _queue_tetris("date_on", on ? "1" : "0");
    } else if (act == "tetris_date_style") {
        int c = -1;
        if (v.is<int>()) {
            c = v.as<int>();
        } else if (v.is<const char*>()) {
            const char* s = v.as<const char*>();
            if (!strcmp(s, "numeric")) c = 0;
            else if (!strcmp(s, "text")) c = 1;
            else if (!strcmp(s, "custom")) c = 2;
        }
        if (c >= 0 && c <= 2) {
            String s(c);
            _queue_tetris("date_style", s.c_str());
        }
    } else if (act == "tetris_date_fmt") {
        String s;
        if (v.is<const char*>()) s = v.as<const char*>();
        else if (v.is<int>()) s = String(v.as<int>());
        if (s.length()) _queue_tetris("date_fmt", s.c_str());
    } else if (act == "tetris_date_mon") {
        int c = -1;
        if (v.is<int>()) {
            c = v.as<int>() ? 1 : 0;
        } else if (v.is<const char*>()) {
            const char* s = v.as<const char*>();
            if (!strcmp(s, "full")) c = 1;
            else if (!strcmp(s, "short")) c = 0;
        }
        if (c >= 0) _queue_tetris("date_mon", c ? "1" : "0");
    } else if (act == "tetris_date_rgb") {
        int r, g, b;
        if (v.is<const char*>() && sscanf(v.as<const char*>(), "%d,%d,%d", &r, &g, &b) == 3) {
            r = constrain(r, 0, 255);
            g = constrain(g, 0, 255);
            b = constrain(b, 0, 255);
            uint16_t c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
            String s(c);
            _queue_tetris("date_color", s.c_str());
        }
    } else if (act.startsWith("eff_control_")) {
        if (v.is<int>())
            _queue_cmd(CmdType::eff_ctrl, v.as<int>(), nullptr, act.c_str(), atoi(act.c_str() + 12));
    } else if (act == "eff_sw_next") {
        _queue_cmd(CmdType::eff_next, 0, nullptr, act.c_str());
    } else if (act == "eff_sw_prev") {
        _queue_cmd(CmdType::eff_prev, 0, nullptr, act.c_str());
    } else if (act == "eff_sw_idx") {
        if (v.is<int>()) _queue_cmd(CmdType::eff_idx, v.as<int>(), nullptr, act.c_str());
    }
}

void _hook_client() {
    if (!embui.mqttClient) {
        _hooked_client = nullptr;
        return;
    }
    if (_hooked_client == embui.mqttClient.get()) return;
    embui.mqttClient->onMessage(_mqtt_on_message);
    _hooked_client = embui.mqttClient.get();
    LOGD(T_Main, println, "MQTT: raw command handler attached");
}

void _tetris_set(const char* key, const char* value) {
    JsonDocument doc;
    embuifs::deserializeFile(doc, T_mod_mgr_cfg);
    if (doc.isNull()) doc.to<JsonObject>();
    JsonObject cfg = doc[T_tetrisclock].is<JsonObject>()
                         ? doc[T_tetrisclock].as<JsonObject>()
                         : doc[T_tetrisclock].to<JsonObject>();

    if (!strcmp(key, "date_fmt"))
        cfg[key] = value;
    else
        cfg[key] = atoi(value);

    embuifs::serialize2file(doc, T_mod_mgr_cfg);

    // apply live only if the module is running; setConfig() would spawn a stopped module
    if (zookeeper.getModuleStatus(T_tetrisclock))
        zookeeper.setConfig(T_tetrisclock, cfg);

    _tetris_dirty = true;
}

void _process_pending() {
    PendingCmd cmd;
    {
        std::lock_guard<std::mutex> lock(_cmd_mtx);
        if (!_cmd_ready) return;
        cmd = _cmd;
        _cmd_ready = false;
    }

    switch (cmd.type) {
        case CmdType::power:
            myLamp.power(cmd.val != 0);
            break;
        case CmdType::brightness: {
            int b = cmd.val;
            EVT_POST_DATA(LAMP_SET_EVENTS, e2int(evt::lamp_t::brightness), &b, sizeof(b));
            break;
        }
        case CmdType::effect_name:
            _switch_effect_by_name(cmd.name);
            break;
        case CmdType::module:
            cmd.val ? zookeeper.start(cmd.name) : zookeeper.stop(cmd.name);
            break;
        case CmdType::demo:
            myLamp.setDemoMode(cmd.val != 0);
            break;
        case CmdType::demo_rnd_order:
            myLamp.setDemoRndSwitch(cmd.val != 0);
            break;
        case CmdType::demo_rnd_ctrls:
            myLamp.setDemoRndEffControls(cmd.val != 0);
            break;
        case CmdType::fade:
            myLamp.setFaderFlag(cmd.val != 0);
            break;
        case CmdType::wipe:
            myLamp.setClearingFlag(cmd.val != 0);
            break;
        case CmdType::lcurve: {
            luma::curve c = static_cast<luma::curve>(cmd.val);
            myLamp.setLumaCurve(c);
            myLamp.effwrkr.setLumaCurve(c);
            break;
        }
        case CmdType::eff_ctrl:
            if (cmd.idx >= 0)
                myLamp.effwrkr.setControlValue(cmd.idx, cmd.val);
            break;
        case CmdType::tetris_cfg:
            _tetris_set(cmd.name, cmd.sval);
            break;
        case CmdType::eff_next:
            myLamp.switcheffectStep(1);
            break;
        case CmdType::eff_prev:
            myLamp.switcheffectStep(-1);
            break;
        case CmdType::eff_idx:
            myLamp.switcheffect(effswitch_t::num, static_cast<effect_t>(cmd.val));
            break;
        default:
            return;
    }

    if (cmd.action[0])
        embui.publish(MQTT_ACK, cmd.action, false);
}

} // namespace


// Build Rect MQTT settings page without exposing the stored password.
void _page_settings_mqtt_masked(Interface* interf) {
    if (!interf) return;

    interf->json_frame_interface();
    interf->json_section_uidata();
    interf->uidata_pick("sys.settings.mqtt");
    interf->json_section_end();

    interf->json_section_content();
    interf->constant(P_MQTTTopic, embui.mqttPrefix().c_str());
    interf->json_section_end();

    interf->json_section_begin(P_value);
    interf->value(V_mqtt_enable, embui.getConfig()[V_mqtt_enable]);
    interf->value(V_mqtt_host, embui.getConfig()[V_mqtt_host]);
    interf->value(V_mqtt_port, embui.getConfig()[V_mqtt_port].as<int>());
    interf->value(V_mqtt_user, embui.getConfig()[V_mqtt_user].as<const char*>());
    // never send the stored password to the browser; empty means "keep current"
    interf->value(V_mqtt_pass, "");
    interf->value(V_mqtt_topic, embui.getConfig()[V_mqtt_topic].as<const char*>());
    int ka = embui.getConfig()[V_mqtt_ka];
    if (!ka) ka = 30;
    interf->value(V_mqtt_ka, ka);
    interf->json_frame_flush();
}

void _sys_page_safe(Interface* interf, JsonVariantConst data, const char* action) {
    if (data.as<int>() == static_cast<int>(basicui::page::mqtt))
        _page_settings_mqtt_masked(interf);
    else
        basicui::show_uipage(interf, data, action);
}

// EmbUI bug workaround: after a successful connect its reconnect task pointer
// becomes null, and mqttStop() dereferences it -> crash/reboot. Save config
// first and revive the task before stopping, so mqttStop() is safe.
void _mqtt_settings_safe(Interface* interf, JsonVariantConst data, const char* action) {
    if (!data.is<JsonObjectConst>()) return;

    JsonObject cfg = embui.getConfig();
    const bool enable = data["mqtt_ena"];

    if (enable)
        cfg["mqtt_ena"] = true;
    else
        cfg.remove("mqtt_ena");

    auto set_str = [&](const char* key) {
        if (data[key])
            cfg[key] = data[key];
        else
            cfg.remove(key);
    };

    set_str("mqtt_host");

    if (data["mqtt_port"])
        cfg["mqtt_port"] = data["mqtt_port"];
    else
        cfg.remove("mqtt_port");

    set_str("mqtt_user");

    // keep the existing password when the field is left empty
    const char* pass = data["mqtt_pass"].as<const char*>();
    if (pass && *pass)
        cfg["mqtt_pass"] = pass;

    set_str("mqtt_topic");

    if (data["mqtt_ka"])
        cfg["mqtt_ka"] = data["mqtt_ka"];
    else
        cfg.remove("mqtt_ka");

    // persist before touching the MQTT client
    embui.autosave(true);

    if (!enable) {
        if (embui.mqttClient) {
            if (embui.mqttClient->connected()) {
                // Do NOT delete the client here: mqttStop() deletes it while the
                // AsyncTCP callbacks are active and can crash/reboot the device.
                // A graceful disconnect is enough; the reconnect task is already
                // stopped after a successful connection.
                embui.mqttClient->disconnect(true);
            } else {
                // disconnected client: deleting it is safe
                embui.mqttReconnect();
                embui.mqttStop();
            }
        }
    } else {
        if (embui.mqttClient)
            embui.mqttReconnect();   // creates the reconnect task and connects
        else
            embui.mqttStart();       // first start, client does not exist yet
    }

    if (interf) basicui::page_system_settings(interf, {});
}

void mqtt_hass_setup() {
    embui.action.replace("sys_page",
        [](Interface *interf, JsonVariantConst data, const char *action) { _sys_page_safe(interf, data, action); });
    embui.action.replace("sys_ntwrk_mqtt",
        [](Interface *interf, JsonVariantConst data, const char *action) { _mqtt_settings_safe(interf, data, action); });
    embui.action.add(A_eff_set_name,
        [](Interface *interf, JsonVariantConst data, const char *action) { _eff_set_name_cb(interf, data, action); });
    _arm_will();
    _hook_client();
}

void mqtt_hass_loop() {
    _arm_will();
    _hook_client();
    _process_pending();

    if (!embui.mqttAvailable()) {
        _connected = false;
        return;
    }

    if (!_connected) {
        _connected = true;
        LOGI(T_Main, println, "MQTT: connected, publishing Home Assistant discovery");
        embui.publish(MQTT_ONLINE, PAYLOAD_ONLINE, true);
        _last_bri_scale = myLamp.getBrightnessScale();
        _publish_discovery();
        _publish_state(true);
        _last_check = millis();
        return;
    }

    if ((uint32_t)(millis() - _last_check) < 1000) return;
    _last_check = millis();
    _publish_state(false);
}
