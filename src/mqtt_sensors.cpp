#include "mqtt_sensors.hpp"

#include <list>
#include <memory>
#include <mutex>
#include <vector>

#include <WiFi.h>
#include <AsyncMqttClient.h>

#include "EmbUI.h"
#include "char_const.h"
#include "log.h"

namespace {

struct SensorEntry {
    const void* owner;
    String topic;
    mqtt_sensor_cb_t cb;
};

std::list<SensorEntry> _entries;
std::mutex _mtx;

// A separate MQTT client is used for sensor topics. EmbUI's own MQTT parser
// assumes that every received topic belongs to its prefix and may otherwise
// truncate/crash on foreign topics. A dedicated client keeps HA state topics
// completely out of EmbUI's message path.
std::unique_ptr<AsyncMqttClient> _client;
String _host, _user, _pass, _client_id, _status_topic;
uint16_t _port{1883};
uint32_t _last_try{0};
bool _connected{false};

void _subscribe_all() {
    if (!_client || !_client->connected()) return;

    std::vector<String> topics;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        topics.reserve(_entries.size());
        for (const auto& e : _entries)
            topics.push_back(e.topic);
    }

    for (const auto& t : topics)
        _client->subscribe(t.c_str(), 0);
}

void _on_connect(bool /*sessionPresent*/) {
    _connected = true;
    LOGI(T_Main, println, "MQTT sensors: connected");
    if (_status_topic.length())
        _client->publish(_status_topic.c_str(), 0, true, "1", 1);
    _subscribe_all();
}

void _on_disconnect(AsyncMqttClientDisconnectReason reason) {
    _connected = false;
    LOGW(T_Main, printf, "MQTT sensors: disconnected (%u)\n", static_cast<unsigned>(reason));
}

void _on_message(char* topic, char* payload, AsyncMqttClientMessageProperties /*properties*/,
                 size_t len, size_t index, size_t total) {
    if (index || len != total || !topic || !payload) return;
    mqtt_sensors_dispatch(topic, payload, len);
}

void _ensure_client() {
    if (_client) return;

    JsonObject cfg = embui.getConfig();
    // EmbUI stores the MQTT enable flag under the key "mqtt_ena"
    if (!cfg["mqtt_ena"].as<bool>()) return;

    const char* host = cfg["mqtt_host"] | "";
    if (!host || !*host) return;

    _host = host;
    _port = cfg["mqtt_port"] | 1883;

    const char* user = cfg["mqtt_user"] | "";
    const char* pass = cfg["mqtt_pass"] | "";
    _user = user ? user : "";
    _pass = pass ? pass : "";
    _client_id = String(embui.macid()) + "-sensors";
    _status_topic = String(embui.mqttPrefix()) + "pub/sensors/online";

    _client = std::make_unique<AsyncMqttClient>();
    _client->setClientId(_client_id.c_str());
    _client->setServer(_host.c_str(), _port);
    _client->setCredentials(_user.c_str(), _pass.c_str());
    _client->setKeepAlive(30);
    _client->setWill(_status_topic.c_str(), 0, true, "0", 1);
    _client->onConnect(_on_connect);
    _client->onDisconnect(_on_disconnect);
    _client->onMessage(_on_message);

    LOGI(T_Main, printf, "MQTT sensors: client for %s:%u\n", _host.c_str(), _port);
}

} // namespace


void mqtt_sensors_register(const void* owner, const char* topic, mqtt_sensor_cb_t cb) {
    if (!owner || !topic || !*topic || !cb) return;

    {
        std::lock_guard<std::mutex> lock(_mtx);
        _entries.push_back(SensorEntry{owner, String(topic), std::move(cb)});
    }

    if (_client && _client->connected())
        _client->subscribe(topic, 0);
}

void mqtt_sensors_unregister(const void* owner) {
    std::lock_guard<std::mutex> lock(_mtx);
    _entries.remove_if([owner](const SensorEntry& e) { return e.owner == owner; });
}

void mqtt_sensors_resubscribe() {
    _subscribe_all();
}

void mqtt_sensors_dispatch(const char* topic, const char* payload, size_t len) {
    if (!topic || !payload) return;

    std::vector<mqtt_sensor_cb_t> callbacks;
    {
        std::lock_guard<std::mutex> lock(_mtx);
        for (const auto& e : _entries)
            if (e.topic == topic)
                callbacks.push_back(e.cb);
    }

    for (const auto& cb : callbacks)
        cb(payload, len);
}

void mqtt_sensors_loop() {
    if (!_client) {
        if (millis() - _last_try < 5000) return;
        _last_try = millis();
        _ensure_client();
        if (!_client) return;
    }

    if (!_client->connected() && WiFi.status() == WL_CONNECTED) {
        if (millis() - _last_try < 5000) return;
        _last_try = millis();
        _client->connect();
    }
}
