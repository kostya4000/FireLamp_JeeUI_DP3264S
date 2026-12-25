/*
Copyright © 2023-2024 Emil Muratov (Vortigont)
Copyright © 2020 Dmytro Korniienko (kDn)

    This file is part of FireLamp_JeeUI.

    FireLamp_JeeUI is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    FireLamp_JeeUI is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with FireLamp_JeeUI.  If not, see <https://www.gnu.org/licenses/>.

  (Этот файл — часть FireLamp_JeeUI.

   FireLamp_JeeUI - свободная программа: вы можете перераспространять ее и/или
   изменять ее на условиях Стандартной общественной лицензии GNU в том виде,
   в каком она была опубликована Фондом свободного программного обеспечения;
   либо версии 3 лицензии, либо (по вашему выбору) любой более поздней
   версии.

   FireLamp_JeeUI распространяется в надежде, что она будет полезной,
   но БЕЗО ВСЯКИХ ГАРАНТИЙ; даже без неявной гарантии ТОВАРНОГО ВИДА
   или ПРИГОДНОСТИ ДЛЯ ОПРЕДЕЛЕННЫХ ЦЕЛЕЙ. Подробнее см. в Стандартной
   общественной лицензии GNU.

   Вы должны были получить копию Стандартной общественной лицензии GNU
   вместе с этой программой. Если это не так, см.
   <https://www.gnu.org/licenses/>.)
*/

#include "main.h"
#include <LittleFS.h>
#include "filehelpers.hpp"
#include "lamp.h"
#include "interface.h"
#include "display.hpp"
#include "evtloop.h"
#include "devices.h"
#include "components.hpp"
#include "log.h"
#include "mqtt_hass.hpp"
#include "mqtt_sensors.hpp"
#include "modules/pixelclock/weather/weather.h"

// restores LED fb config from file
void led_fb_setup();

// Reads /display.json before the display is started. DMA backends (FM6373
// driver 7, DP3264S DMA drivers 8/9) need the LCD_CAM peripheral initialised
// before the Wi-Fi/PHY stack.
static bool display_needs_early_start() {
#if !defined(CONFIG_IDF_TARGET_ESP32S3)
    return false;   // S-PWM/LCD_CAM backends are ESP32-S3 only
#else
    File f = LittleFS.open("/display.json", "r");
    // Missing/broken config falls back to the DP3264S DMA panel, which also
    // needs LCD_CAM initialized before the Wi-Fi/PHY stack.
    if (!f) return true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (err) return true;
    // Every HUB75 backend (universal I2S DMA drivers 0..5 as well as
    // FM6373/DP3264S drivers 6..9) drives the panel through LCD_CAM/GDMA and
    // must be initialized before Wi-Fi/PHY on ESP32-S3.
    const JsonVariantConst dtype = doc["dtype"];
    if (dtype.is<int>())
        return dtype.as<int>() == 1;
    return !doc["hub75"].isNull();
#endif
}


// Arduino setup
void setup() {
    // debug console
#if ARDUINO_USB_CDC_ON_BOOT == 1
    Serial.begin();
    // Needed in OTG Mode
#if ARDUINO_USB_MODE == 0
    Serial.setDebugOutput(true);
#endif
    // let USB-serial connect
    //#if EMBUI_DEBUG_LEVEL > 3 || LAMP_DEBUG_LEVEL > 3
    delay(2000);
    //#endif
#else
    Serial.begin(115200);
#endif

    LOGI(T_Main, printf, "Setup: free heap: %luk, PSRAM:%luk\n\n", ESP.getFreeHeap()/1024, ESP.getFreePsram()/1024);

    // Start event loop task
    evt::start();
    // event bus sniffer
    //evt::debug();

    set_static_http_handlers();
    // Mount FS early so the display config can be inspected. DMA backends start
    // before Wi-Fi because LCD_CAM must be initialised before the Wi-Fi/PHY stack.
    if (!LittleFS.begin(true))
        LOGE(T_Main, println, "LittleFS mount failed - settings will not persist");
    const bool early_display = display_needs_early_start();
    if (early_display) display.start();

    //  *** EmbUI ***
    // Инициализируем EmbUI фреймворк - загружаем конфиг, запускаем WiFi и все зависимые от него службы
    embui.begin();
    // change periodic WebUI publish interval
    embui.setPubInterval(30);

    // register EmbUI action callbacks
    embui_actions_register();

    if (!early_display) display.start();

    // Load tm1637 if enabled
    tm1637_setup();
    // Load button support if enabled
    button_cfg_load();
    // Load DFPlayer support if enabled
    dfplayer_cfg_load();

    // Lamp object initialization must be done AFTER display.start(), so that display object could create pixel buffer first
    myLamp.lamp_init();

    // Hookup IPC event publisher callback
    ESP_ERROR_CHECK(esp_event_handler_instance_register_with(evt::get_hndlr(), LAMP_CHANGE_EVENTS, ESP_EVENT_ANY_ID, event_publisher, NULL, NULL));

    // GPIO controller
    gpio_ctl.start();
    // spawn Modules instances from saved configurations, this must be done AFTER display initialisation
    LOGI(T_Main, println, "Starting modules");
    zookeeper.start();
    zookeeper.setHandlers();

    // Home Assistant MQTT discovery + state publishing
    mqtt_hass_setup();


    // this does not work at all
    // https://forum.arduino.cc/t/locale-and-parsing-of-time/1216452
    // https://www.esp32.com/viewtopic.php?t=6335
    //setlocale(LC_TIME, "ru_RU.utf8");
    //setlocale(LC_ALL, "ru_RU.utf8");
    //std::locale::global(std::locale("C"));

    LOGI(T_Main, printf, "Setup complete: free heap: %uk, PSRAM:%uk\n\n", ESP.getFreeHeap()/1024, ESP.getFreePsram()/1024);
}   // End setup()


void loop() {
    embui.handle(); // цикл, необходимый фреймворку
    mqtt_hass_loop();
    mqtt_sensors_loop();
    weatherLoop();
    // do not have anything usefull there except mike and ftp
    vTaskDelay(1);
}
