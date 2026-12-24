/*
    This file is a part of FireLamp_JeeUI project
    https://github.com/vortigont/FireLamp_JeeUI

    Copyright © 2023-2024 Emil Muratov (vortigont)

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

#include "components.hpp"
#include "embuifs.hpp"
#include "Wire.h"

GPIO_Controller gpio_ctl;
// Module Manager instance
ModuleManager zookeeper;





void GPIO_Controller::start(){
  setup_gpios();
}

void GPIO_Controller::setup_gpios(){
  // GPIO's
  JsonDocument doc;
  if (!embuifs::deserializeFile(doc, TCONST_fcfg_gpio)){
    // panel/matrix control fet gpio
    _fet = doc[T_fet][T_gpio] | static_cast<int>(GPIO_NUM_NC);
    _fet_ll = doc[T_fet][T_logicL];
    // gpio that controls FET (for disabling matrix)
    if (_fet > static_cast<int>(GPIO_NUM_NC)){
      pinMode(_fet, OUTPUT);
      digitalWrite(_fet, !_fet_ll);
      // trace panel events 
      _events_subsribe();
    }
  }

  const char* keys[2] = {T_i2c0, T_i2c1};
  TwoWire* wires[2] = {&Wire, &Wire1};
  for (uint8_t n = 0; n < 2; ++n){
    _i2c[n] = I2CBusCfg{};
    JsonObject o = doc[keys[n]];
    if (o.isNull()) continue;

    // Old configs (and files created before the "enable" checkbox existed)
    // have no enable key; treat that as enabled when valid pins are given.
    bool en = o["enable"] | true;
    int sda = o[T_sda] | -1;
    int scl = o[T_scl] | -1;
    if (!en){
      LOGI(T_sensors, printf, "i2c%u disabled by config\n", n);
      continue;
    }
    if (sda < 0 || scl < 0 || sda == scl){
      LOGE(T_sensors, printf, "i2c%u bus pins are not configured, sda:%d, scl:%d\n", n, sda, scl);
      continue;
    }

    TwoWire* w = wires[n];
    w->setTimeOut(100);          // ms per transaction; prevents endless lockups
    if (!w->begin((int)sda, (int)scl, 100000)){
      LOGE(T_sensors, printf, "i2c%u init err, sda:%d, scl:%d\n", n, sda, scl);
      continue;
    }
    w->setClock(100000);
    w->setTimeOut(100);
    _i2c[n].sda = (int8_t)sda;
    _i2c[n].scl = (int8_t)scl;
    _i2c[n].configured = true;
    LOGI(T_sensors, printf, "i2c%u bus initialized, sda:%d, scl:%d\n", n, sda, scl);
  }
}

TwoWire* GPIO_Controller::i2c_bus(uint8_t num) const {
  if (num > 1 || !_i2c[num].configured) return nullptr;
  return num == 0 ? &Wire : &Wire1;
}

bool GPIO_Controller::i2c_configured(uint8_t num) const {
  return num <= 1 && _i2c[num].configured;
}

bool GPIO_Controller::i2c_recover(uint8_t num) {
  if (num > 1 || !_i2c[num].configured) return false;
  TwoWire* w = (num == 0) ? &Wire : &Wire1;
  const int sda = _i2c[num].sda;
  const int scl = _i2c[num].scl;
  LOGW(T_sensors, printf, "recovering i2c%u bus (sda:%d scl:%d)\n", num, sda, scl);

  w->end();
  delay(2);

  // Bit-bang up to 9 clock pulses to release a slave that holds SDA low.
  pinMode(sda, INPUT_PULLUP);
  pinMode(scl, OUTPUT);
  digitalWrite(scl, HIGH);
  delayMicroseconds(10);
  for (int i = 0; i < 9 && digitalRead(sda) == LOW; ++i){
    digitalWrite(scl, LOW);
    delayMicroseconds(10);
    digitalWrite(scl, HIGH);
    delayMicroseconds(10);
  }
  // Emit a STOP condition: SDA low -> high while SCL is high.
  pinMode(sda, OUTPUT);
  digitalWrite(sda, LOW);
  delayMicroseconds(10);
  digitalWrite(scl, HIGH);
  delayMicroseconds(10);
  digitalWrite(sda, HIGH);
  delayMicroseconds(10);
  pinMode(sda, INPUT_PULLUP);
  pinMode(scl, INPUT_PULLUP);

  w->setTimeOut(100);
  bool ok = w->begin(sda, scl, 100000);
  if (ok){
    w->setClock(100000);
    w->setTimeOut(100);
  }
  LOGI(T_sensors, printf, "i2c%u recovery %s\n", num, ok ? "ok" : "failed");
  return ok;
}

void GPIO_Controller::_events_subsribe(){
  esp_event_handler_instance_register_with(evt::get_hndlr(), LAMP_CHANGE_EVENTS, ESP_EVENT_ANY_ID,
  [](void* self, esp_event_base_t base, int32_t id, void* data){ static_cast<GPIO_Controller*>(self)->_event_picker_change(id, data); },
  this, &_change_events_hndlr);
}

void GPIO_Controller::_events_unsubsribe(){
  if (_change_events_hndlr)
    esp_event_handler_instance_unregister_with(evt::get_hndlr(), LAMP_CHANGE_EVENTS, ESP_EVENT_ANY_ID, _change_events_hndlr);
}

void GPIO_Controller::_event_picker_change(int32_t id, void* data){
  switch (static_cast<evt::lamp_t>(id)){
    case evt::lamp_t::pwron :
      // enable panel power via MOSFET
      if (_fet > static_cast<int>(GPIO_NUM_NC)) digitalWrite(_fet,  _fet_ll);
      break;
    case evt::lamp_t::pwroff :
      // disable panel power via MOSFET
      if (_fet > static_cast<int>(GPIO_NUM_NC)) digitalWrite(_fet,  !_fet_ll);
      break;

    default:;
  }

}
