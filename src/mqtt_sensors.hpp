#pragma once

#include <cstddef>
#include <functional>

/**
 * @brief Registry for MQTT topics consumed by UI modules (e.g. HA sensors).
 *
 * Allows multiple modules to subscribe to arbitrary broker topics. The actual
 * MQTT client belongs to EmbUI; this registry only keeps a topic->callback map
 * and (re)subscribes topics when the broker connection is established.
 */

using mqtt_sensor_cb_t = std::function<void(const char* payload, size_t len)>;

void mqtt_sensors_register(const void* owner, const char* topic, mqtt_sensor_cb_t cb);
void mqtt_sensors_unregister(const void* owner);

// subscribe all registered topics on the current MQTT client (call on connect)
void mqtt_sensors_resubscribe();

// dispatch an incoming message to matching callbacks (call from MQTT onMessage)
void mqtt_sensors_dispatch(const char* topic, const char* payload, size_t len);

// keeps the dedicated sensor MQTT client connected (call from loop())
void mqtt_sensors_loop();
