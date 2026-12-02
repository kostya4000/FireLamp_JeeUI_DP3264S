#pragma once

/**
 * @brief MQTT Home Assistant integration
 *
 * Publishes retained MQTT Discovery configs and the lamp's current state,
 * so the lamp and its modules appear in Home Assistant automatically.
 */

// set Last Will (availability), register extra MQTT actions
void mqtt_hass_setup();

// called from loop(), detects connect/disconnect, publishes discovery and state
void mqtt_hass_loop();
