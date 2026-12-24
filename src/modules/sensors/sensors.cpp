/*
 *  This is a sensors class code derived from Infoclock project - https://github.com/vortigont/infoclock
 *
 *  Author      : Emil Muratov
 *
 *  This file        : sensors.h
 *  This file Author : Emil Muratow
 *
 *  Description      : sensors poller/parser
 *
 */
#include <format>
#include <string_view>
#include <cmath>
#include "components.hpp"
#include "modules/mod_textq.hpp"
#include "Wire.h"
#include "sensors.hpp"
#include "rtc_clock.hpp"
#include "EmbUI.h"
#include "log.h"

#define SENSOR_UPD_PERIOD   10  // Default Update rate in seconds
#define SENSOR_DATA_BUFSIZE 25  // chars for sensors formatted data
#define SENSOR_RETRY_PERIOD 15000 // offline sensor re-init retry, ms

// configuration file name
static constexpr const char T_sensors_cfg[] = "sensors.json";

// List of sensor types
static constexpr const char T_Bosch_BMx[] = "Bosch_BMx";
static constexpr const char T_Si70xx[] = "Si70xx";
static constexpr const char T_SGP30[] = "SGP30";
static constexpr const char T_RTC[] = "RTC";
static constexpr const char T_bus[] = "bus";

static uint8_t sht_crc8(uint8_t msb, uint8_t lsb){
  uint8_t crc = 0;
  const uint8_t data[2] = {msb, lsb};
  for (uint8_t b : data){
    crc ^= b;
    for (uint8_t bit = 0; bit < 8; ++bit)
      crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
  }
  return crc;
}

// ======= Bus-aware BME280/BMP280 driver

bool BME280_Wire::WriteRegister(uint8_t addr, uint8_t data){
  if (!_w) return false;
  _w->beginTransmission(_addr);
  _w->write(addr);
  _w->write(data);
  return _w->endTransmission() == 0;
}

bool BME280_Wire::ReadRegister(uint8_t addr, uint8_t data[], uint8_t length){
  if (!_w) return false;
  memset(data, 0, length);
  _w->beginTransmission(_addr);
  _w->write(addr);
  if (_w->endTransmission(true) != 0) return false;
  size_t got = _w->requestFrom((uint8_t)_addr, (size_t)length);
  if (got != (size_t)length) return false;
  uint8_t ord = 0;
  while (_w->available() && ord < length)
    data[ord++] = (uint8_t)_w->read();
  return ord == length;
}

// ======= Bus-aware HTU2x / SHT2x / Si70xx driver

bool SHTxxDriver::probeAddr(uint8_t addr){
  if (!_w) return false;
  _w->beginTransmission(addr);
  return _w->endTransmission(true) == 0;
}

bool SHTxxDriver::writeBytes(const uint8_t* data, size_t n){
  if (!_w) return false;
  _w->beginTransmission(_addr);
  _w->write(data, n);
  return _w->endTransmission(true) == 0;
}

bool SHTxxDriver::readBytes(uint8_t* data, size_t n){
  if (!_w) return false;
  size_t got = _w->requestFrom((uint8_t)_addr, (uint8_t)n);
  if (got != n) return false;
  for (size_t i = 0; i < n; ++i)
    data[i] = _w->available() ? (uint8_t)_w->read() : 0;
  return true;
}

uint16_t SHTxxDriver::readDeviceID(){
  const uint8_t cmd[2] = {0xFC, 0xC9};   // read 2nd memory area (SNB3, SNB2)
  if (!writeBytes(cmd, 2)) return 0xFFFF;
  uint8_t b[3];
  if (!readBytes(b, 3)) return 0xFFFF;
  if (sht_crc8(b[0], b[1]) != b[2]) return 0xFFFF;
  return (uint16_t)b[0];                  // chip id is the top byte
}

bool SHTxxDriver::readRaw(uint8_t cmd, uint16_t delay_ms, uint16_t& raw){
  // NOHOLD measurement: sensor does not stretch SCL, so a stalled conversion
  // cannot lock the bus and the timeout/retry logic gets a clean error.
  if (!writeBytes(&cmd, 1)) return false;
  delay(delay_ms);
  uint8_t b[3];
  if (!readBytes(b, 3)) return false;
  if (sht_crc8(b[0], b[1]) != b[2]) return false;
  raw = ((uint16_t)b[0] << 8) | b[1];
  raw &= 0xFFFC;                          // clear status bits
  return true;
}

bool SHTxxDriver::begin(TwoWire* w, uint8_t model){
  _w = w;
  if (!_w) return false;
  delay(20);                              // power-on stabilization

  if (model == 5){
    // Auto-detect: 0x40 is shared by HTU2x/SHT2x/Si700x/Si702x, 0x41 is Si701x.
    if (probeAddr(0x40)){
      _addr = 0x40;
      uint16_t id = readDeviceID();
      model = (id == 0x32) ? 1 : 4;       // 0x32 = HTU2xD/SHT2x, otherwise Si70xx
    } else if (probeAddr(0x41)){
      _addr = 0x41;
      model = 3;                          // Si701x
    } else {
      return false;
    }
  } else {
    if (model > 4) model = 4;
    _addr = (model == 3) ? 0x41 : 0x40;
    if (!probeAddr(_addr)) return false;
  }
  _model = model;

  const uint8_t reset = 0xFE;             // soft reset
  if (!writeBytes(&reset, 1)) return false;
  delay(20);
  const uint8_t cfg[2] = {0xE6, 0x00};    // user register: 12-bit RH / 14-bit T, heater off
  if (!writeBytes(cfg, 2)) return false;
  delay(5);
  return true;
}

bool SHTxxDriver::read(float& temp, float& rh){
  uint16_t raw_rh = 0, raw_t = 0;
  if (!readRaw(0xF5, 35, raw_rh)) return false;   // NOHOLD RH
  if (!readRaw(0xF3, 95, raw_t)) return false;    // NOHOLD T
  float h = (125.0f * (float)raw_rh) / 65536.0f - 6.0f;
  if (h < 0.0f) h = 0.0f;
  if (h > 100.0f) h = 100.0f;
  float t = (175.72f * (float)raw_t) / 65536.0f - 46.85f;
  if (!std::isfinite(t) || t < -50.0f || t > 130.0f) return false;
  temp = t;
  rh = h;
  return true;
}

// ======= GenericSensor

bool GenericSensor::run(){
  uint32_t now = millis();
  if (now - last_poll_tstamp >= 1000 * poll_rate){
    last_poll_tstamp = now;
    if (!poll()){
      LOGW(T_sensors, printf, "sensor id:%d bus:%u poll failed, marking offline\n", (int)id, (unsigned)bus);
      online = false;
      last_retry_tstamp = now;
      return false;
    }
  }
  return true;
}

// ======= SGP30 gas sensor driver factory helpers

// ======= SensorManager

SensorManager::SensorManager() : GenericModule(T_sensors, false){
  _bosch.descr = "Комната"; _bosch.rate = 20; _bosch.stream = 0;
  _sht.descr   = "Комната"; _sht.model = 5; _sht.rate = 30; _sht.stream = 0;
  _sgp.descr   = "воздух";  _sgp.rate = 10; _sgp.stream = 0;
  _rtc_descr   = "RTC Clock"; _rtc_model = 1;
  set( 1000, TASK_FOREVER, [this](){ _poll_sensors(); } );
  ts.addTask(*this);
}

SensorManager::~SensorManager(){
  ts.deleteTask(*this);
}

void SensorManager::load_cfg(JsonVariantConst cfg){
  // we assume that i2c buses were initialized earlier via gpio_ctl
  // destroy all sensors
  _sensors.clear();

  LOGD(T_sensors, println, "creating sensors pool");
  JsonArrayConst arr = cfg[T_sensors];

  if (!arr.isNull()) {
    // Legacy schema: { "sensors": [ {type, enabled, ...}, ... ] }
    _bosch.enabled = _sht.enabled = _sgp.enabled = false;
    _rtc_enabled = false;
    _bosch.bus = _sht.bus = _sgp.bus = _rtc_bus = 0;
    for (JsonVariantConst v : arr) {
      if (!v[T_type].is<const char*>()) continue;
      const char* tp = v[T_type].as<const char*>();
      if (!strcmp(tp, T_Bosch_BMx)) {
        _bosch.enabled = v[T_enabled] | false;
        _bosch.descr = (const char*)(v[T_descr] | "Комната");
        _bosch.rate = v[T_publish_rate] | 20;
        _bosch.stream = v[T_destination] | 0;
        _bosch.temp_offset = v["temp_offset"] | 0.0f;
        _bosch.bus = v[T_bus] | 0;
      } else if (!strcmp(tp, T_Si70xx)) {
        _sht.enabled = v[T_enabled] | false;
        _sht.model = v[T_model] | 0;
        _sht.descr = (const char*)(v[T_descr] | "Комната");
        _sht.rate = v[T_publish_rate] | 30;
        _sht.stream = v[T_destination] | 0;
        _sht.temp_offset = v["temp_offset"] | 0.0f;
        _sht.bus = v[T_bus] | 0;
      } else if (!strcmp(tp, T_SGP30)) {
        _sgp.enabled = v[T_enabled] | false;
        _sgp.descr = (const char*)(v[T_descr] | "воздух");
        _sgp.rate = v[T_publish_rate] | 10;
        _sgp.stream = v[T_destination] | 0;
        _sgp.bus = v[T_bus] | 0;
      } else if (!strcmp(tp, T_RTC)) {
        _rtc_enabled = v[T_enabled] | false;
        _rtc_model = v[T_model] | 1;
        _rtc_bus = v[T_bus] | 0;
        if (v[T_descr].is<const char*>()) _rtc_descr = v[T_descr].as<const char*>();
      }
    }
  } else {
    // WebUI schema (flat keys)
    auto getStr = [](JsonVariantConst v, const char* def) -> String {
      return v.is<const char*>() ? String(v.as<const char*>()) : String(def);
    };
    _bosch.enabled = cfg["bosch_enabled"] | false;
    _bosch.descr = getStr(cfg["bosch_descr"], "Комната");
    _bosch.rate = cfg["bosch_rate"] | 20;
    _bosch.stream = cfg["bosch_stream"] | 0;
    _bosch.temp_offset = cfg["bosch_toff"] | 0.0f;
    _bosch.bus = cfg["bosch_bus"] | 0;

    _sht.enabled = cfg["sht_enabled"] | false;
    _sht.model = cfg["sht_model"] | 5;
    if (_sht.model > 5) _sht.model = 5;
    _sht.descr = getStr(cfg["sht_descr"], "Комната");
    _sht.rate = cfg["sht_rate"] | 30;
    _sht.stream = cfg["sht_stream"] | 0;
    _sht.temp_offset = cfg["sht_toff"] | 0.0f;
    _sht.bus = cfg["sht_bus"] | 0;

    _sgp.enabled = cfg["sgp_enabled"] | false;
    _sgp.descr = getStr(cfg["sgp_descr"], "воздух");
    _sgp.rate = cfg["sgp_rate"] | 10;
    _sgp.stream = cfg["sgp_stream"] | 0;
    _sgp.bus = cfg["sgp_bus"] | 0;

    _rtc_enabled = cfg["rtc_enabled"] | false;
    _rtc_model = cfg["rtc_model"] | 1;
    if (_rtc_model < 1 || _rtc_model > 3) _rtc_model = 1;
    _rtc_descr = getStr(cfg["rtc_descr"], "RTC Clock");
    _rtc_bus = cfg["rtc_bus"] | 0;
  }

  if (_bosch.bus > 1) _bosch.bus = 0;
  if (_sht.bus > 1) _sht.bus = 0;
  if (_sgp.bus > 1) _sgp.bus = 0;
  if (_rtc_bus > 1) _rtc_bus = 0;

  if (_bosch.rate < 1) _bosch.rate = 1;
  if (_sht.rate < 1) _sht.rate = 1;
  if (_sgp.rate < 1) _sgp.rate = 1;

  auto spawn_sensor = [&](const char* type, uint8_t model, const SensorSlot& slot, bool with_model) {
    if (!slot.enabled) return;
    sensor_pt s;
    int32_t id = random();
    if (!strcmp(type, T_Bosch_BMx))
      s = std::make_unique<Sensor_Bosch>(id);
    else if (!strcmp(type, T_SGP30))
      s = std::make_unique<Sensor_SGP>(id);
    else if (!strcmp(type, T_Si70xx))
      s = std::make_unique<Sensor_SiSHT>(id);
    else
      return;

    JsonDocument d;
    JsonObject o = d.to<JsonObject>();
    o[T_type] = type;
    o[T_enabled] = true;
    o[T_descr] = slot.descr;
    o[T_publish_rate] = slot.rate;
    o[T_destination] = slot.stream;
    o[T_bus] = slot.bus;
    o["temp_offset"] = slot.temp_offset;
    if (with_model) o[T_model] = model;
    s->load_cfg(o);
    if (!s->init())
      LOGW(T_sensors, printf, "%s init failed (bus %u), will retry\n", type, (unsigned)slot.bus);
    // Keep failed sensors in the pool so the manager can retry / recover them.
    _sensors.emplace_back(std::move(s));
  };

  spawn_sensor(T_Bosch_BMx, 0, _bosch, false);
  spawn_sensor(T_Si70xx, _sht.model, _sht, true);
  spawn_sensor(T_SGP30, 0, _sgp, false);

  if (_rtc_enabled) {
    auto s = std::make_unique<RTC_Clock>(random());
    JsonDocument d;
    JsonObject o = d.to<JsonObject>();
    o[T_type] = T_RTC;
    o[T_enabled] = true;
    o[T_model] = _rtc_model;
    o[T_descr] = _rtc_descr;
    o[T_bus] = _rtc_bus;
    s->load_cfg(o);
    if (!s->init())
      LOGW(T_sensors, println, "RTC init failed, will retry");
    _sensors.emplace_back(std::move(s));
  }
}

void SensorManager::generate_cfg(JsonVariant cfg) const {
  JsonObject o = cfg.to<JsonObject>();
  o.clear();
  o["bosch_enabled"] = _bosch.enabled;
  o["bosch_descr"] = _bosch.descr;
  o["bosch_rate"] = _bosch.rate;
  o["bosch_stream"] = _bosch.stream;
  o["bosch_toff"] = _bosch.temp_offset;
  o["bosch_bus"] = _bosch.bus;

  o["sht_enabled"] = _sht.enabled;
  o["sht_model"] = _sht.model;
  o["sht_descr"] = _sht.descr;
  o["sht_rate"] = _sht.rate;
  o["sht_stream"] = _sht.stream;
  o["sht_toff"] = _sht.temp_offset;
  o["sht_bus"] = _sht.bus;

  o["sgp_enabled"] = _sgp.enabled;
  o["sgp_descr"] = _sgp.descr;
  o["sgp_rate"] = _sgp.rate;
  o["sgp_stream"] = _sgp.stream;
  o["sgp_bus"] = _sgp.bus;

  o["rtc_enabled"] = _rtc_enabled;
  o["rtc_model"] = _rtc_model;
  o["rtc_descr"] = _rtc_descr;
  o["rtc_bus"] = _rtc_bus;
}

void SensorManager::start(){
  // enable periodic poll
  enable();
};

void SensorManager::stop(){
  disable();
};

void SensorManager::_recover_bus(uint8_t bus){
  if (bus > 1 || !gpio_ctl.i2c_configured(bus)) return;
  LOGW(T_sensors, printf, "recovering sensors on i2c%u\n", (unsigned)bus);
  gpio_ctl.i2c_recover(bus);
  // Re-initialize every sensor on this bus so their driver state is in sync
  // with the freshly reset controller and any sensor that was power-cycled.
  for (auto &s : _sensors){
    if ((s->bus & 1) != bus) continue;
    s->setState(false);
    s->markRetry();
    if (s->init()){
      LOGI(T_sensors, printf, "sensor id:%d re-initialized on i2c%u\n", (int)s->id, (unsigned)bus);
    }
  }
}

void SensorManager::_poll_sensors(){
  //LOGV(T_sensors, println, "SM poll");
  bool need_recover[2] = {false, false};
  uint32_t now = millis();
  for (auto &s : _sensors){
    if (!s->getState()){
      // periodic retry of an offline sensor
      if (now - s->lastRetry() >= SENSOR_RETRY_PERIOD){
        s->markRetry();
        if (s->init())
          LOGI(T_sensors, printf, "sensor id:%d recovered on i2c%u\n", (int)s->id, (unsigned)s->bus);
      }
      continue;
    }
    s->run();
    if (!s->getState() && (s->bus & 1) < 2)
      need_recover[s->bus & 1] = true;
  }
  for (uint8_t b = 0; b < 2; ++b)
    if (need_recover[b]) _recover_bus(b);
}



// ======= Bosch sensor
float Sensor_Bosch::RHtoAbsolute (float relHumidity, float tempC) {
  float eSat = 6.11 * pow(10.0, (7.5 * tempC / (237.7 + tempC)));
  float vaporPressure = (relHumidity * eSat) / 100; //millibars
  float absHumidity = 1000 * vaporPressure * 100 / ((tempC + 273) * 461.5); //Ideal gas law with unit conversions
  return absHumidity;
}

uint16_t Sensor_Bosch::doubleToFixedPoint( double number) {
  int power = 1 << 8;
  double number2 = number * power;
  uint16_t value = floor(number2 + 0.5);
  return value;
}

void Sensor_Bosch::load_cfg(JsonVariantConst cfg){
  descr = cfg[T_descr].as<const char*>();
  poll_rate = cfg[T_publish_rate] | SENSOR_UPD_PERIOD;
  scroller_id = cfg[T_destination];
  temp_offset = cfg["temp_offset"] | 0.0f;
  bus = cfg[T_bus] | 0;
}

bool Sensor_Bosch::init(){
  online = false;
  _bosch.reset();
  TwoWire* w = gpio_ctl.i2c_bus(bus);
  if (!w){
    LOGW(T_sensors, printf, "bosch: i2c%u is not configured\n", (unsigned)bus);
    return false;
  }

  // Try both common BME/BMP280 addresses.
  for (uint8_t addr : {0x76, 0x77}){
    auto s = std::make_unique<BME280_Wire>(w, addr);
    if (!s->begin()) continue;
    bool found = false;
    switch (s->chipModel()){
      case BME280::ChipModel_BME280:
        stype = sensor_t::bosch_bme;
        LOGI(T_sensors, printf, "Found BME280 at 0x%02x on i2c%u\n", addr, (unsigned)bus);
        found = true;
        break;
      case BME280::ChipModel_BMP280:
        stype = sensor_t::bosch_bmp;
        LOGI(T_sensors, printf, "Found BMP280 at 0x%02x on i2c%u\n", addr, (unsigned)bus);
        found = true;
        break;
      default:
        break;
    }
    if (found){
      _bosch = std::move(s);
      online = true;
      return true;
    }
  }
  LOGE(T_sensors, printf, "bosch BMx init err on i2c%u\n", (unsigned)bus);
  return false;
}

bool Sensor_Bosch::poll(){
  if (!_bosch) return false;
  _bosch->read(pressure, temp, humidity, BME280::TempUnit_Celsius, BME280::PresUnit_torr);
  if (!std::isfinite(temp) || !std::isfinite(pressure) ||
      (stype == sensor_t::bosch_bme && !std::isfinite(humidity)))
    return false;
  temp += temp_offset;
  auto scroller = zookeeper.getModulePtr(T_txtscroll);

  // no text destination available
  if (!scroller)
    return true;

  std::string buffer = descr;
  buffer += std::format(" Температура: {:.1f}°С, Атмосферное давление: {:.1f}mmHg", temp, pressure);
  if (stype == sensor_t::bosch_bme)
    buffer += std::format(", Влажность: {:.1f}%", humidity);

  TextMessage m(std::move(buffer), 1 /* cnt */, 0 /* interval */, 0 /* duration*/, message_id);
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m), scroller_id);
  return true;
}


// ======= SGP30 gas sensor
void Sensor_SGP::load_cfg(JsonVariantConst cfg){
  descr = cfg[T_descr].as<const char*>();
  poll_rate = 1;
  _pub_rate = cfg[T_publish_rate] | SENSOR_UPD_PERIOD;
  scroller_id = cfg[T_destination];
  bus = cfg[T_bus] | 0;
}

bool Sensor_SGP::init(){
  online = false;
  _sensor.reset();
  TwoWire* w = gpio_ctl.i2c_bus(bus);
  if (!w){
    LOGW(T_sensors, printf, "sgp30: i2c%u is not configured\n", (unsigned)bus);
    return false;
  }
  auto s = std::make_unique<SGP30>();
  if (!s->begin(*w)){
    LOGE(T_sensors, printf, "SGP30 init err on i2c%u\n", (unsigned)bus);
    return false;
  }
  s->initAirQuality();
  _sensor = std::move(s);
  online = true;
  return true;
}

bool Sensor_SGP::poll(){
  if (!_sensor) return false;
  if (_sensor->measureAirQuality() != SGP30_SUCCESS)
    return false;

  uint32_t now = millis();
  if (now - last_pub_tstamp < 1000 * _pub_rate){
    return true;
  }

  last_pub_tstamp = now;

  auto scroller = zookeeper.getModulePtr(T_txtscroll);
  // no text destination available
  if (!scroller)
    return true;
  // todo: need to feed sensor with data from temp/humi sensor if that one is available
  std::string buffer = descr;
  buffer += std::format(" eCO2: {}ppm, TVOC: {}ppb", _sensor->CO2, _sensor->TVOC);

  TextMessage m(std::move(buffer), 1 /* cnt */, 0 /* interval */, 0 /* duration*/, message_id);
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m), scroller_id);
  return true;
}


// ======= SHT/Sixx sensor
void Sensor_SiSHT::load_cfg(JsonVariantConst cfg){
  descr = cfg[T_descr].as<const char*>();
  poll_rate = cfg[T_publish_rate] | SENSOR_UPD_PERIOD;
  scroller_id = cfg[T_destination];
  _sensor_model = cfg[T_model] | 5;
  if (_sensor_model > 5) _sensor_model = 5;
  temp_offset = cfg["temp_offset"] | 0.0f;
  bus = cfg[T_bus] | 0;
}

bool Sensor_SiSHT::init(){
  online = false;
  TwoWire* w = gpio_ctl.i2c_bus(bus);
  if (!w){
    LOGW(T_sensors, printf, "sht: i2c%u is not configured\n", (unsigned)bus);
    return false;
  }
  if (!_sensor.begin(w, _sensor_model)){
    LOGE(T_sensors, printf, "HTU/SHT/Si70xx init err on i2c%u\n", (unsigned)bus);
    return false;
  }
  LOGI(T_sensors, printf, "HTU/SHT/Si70xx initialized on i2c%u (model %u)\n", (unsigned)bus, (unsigned)_sensor_model);
  online = true;
  return true;
}

bool Sensor_SiSHT::poll(){
  if (!_sensor.read(temp, humidity))
    return false;
  temp += temp_offset;

  auto scroller = zookeeper.getModulePtr(T_txtscroll);

  // no text destination available
  if (!scroller)
    return true;

  std::string buffer = descr;
  buffer += std::format(" Температура: {:.1f}°С, Влажность: {:.1f}%", temp, humidity);

  TextMessage m(std::move(buffer), 1 /* cnt */, 0 /* interval */, 0 /* duration */, message_id);
  
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m), scroller_id);
  return true;
}
