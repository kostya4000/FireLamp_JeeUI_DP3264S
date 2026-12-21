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
#include "components.hpp"
#include "modules/mod_textq.hpp"
#include "Wire.h"
#include "sensors.hpp"
#include "rtc_clock.hpp"
#include "EmbUI.h"
#include "log.h"

#define SENSOR_UPD_PERIOD   10  // Default Update rate in seconds
#define SENSOR_DATA_BUFSIZE 25  // chars for sensors formatted data

// configuration file name
static constexpr const char T_sensors_cfg[] = "sensors.json";

// List of sensor types
static constexpr const char T_Bosch_BMx[] = "Bosch_BMx";
static constexpr const char T_Si70xx[] = "Si70xx";
static constexpr const char T_SGP30[] = "SGP30";
static constexpr const char T_RTC[] = "RTC";

void GenericSensor::run(){
  uint32_t now = millis();
  if (now - last_poll_tstamp >= 1000 * poll_rate){
    poll();
    last_poll_tstamp = now;
  }
}


/**
 * default constructor
**/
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
  // we assume that i2c was initialized earlier via gpio_ctl
  // destroy all sensors
  _sensors.clear();

  LOGD(T_sensors, println, "creating sensors pool");
  JsonArrayConst arr = cfg[T_sensors];

  if (!arr.isNull()) {
    // Legacy schema: { "sensors": [ {type, enabled, ...}, ... ] }
    _bosch.enabled = _sht.enabled = _sgp.enabled = false;
    _rtc_enabled = false;
    for (JsonVariantConst v : arr) {
      if (!v[T_type].is<const char*>()) continue;
      const char* tp = v[T_type].as<const char*>();
      if (!strcmp(tp, T_Bosch_BMx)) {
        _bosch.enabled = v[T_enabled] | false;
        _bosch.descr = (const char*)(v[T_descr] | "Комната");
        _bosch.rate = v[T_publish_rate] | 20;
        _bosch.stream = v[T_destination] | 0;
        _bosch.temp_offset = v["temp_offset"] | 0.0f;
      } else if (!strcmp(tp, T_Si70xx)) {
        _sht.enabled = v[T_enabled] | false;
        _sht.model = v[T_model] | 0;
        _sht.descr = (const char*)(v[T_descr] | "Комната");
        _sht.rate = v[T_publish_rate] | 30;
        _sht.stream = v[T_destination] | 0;
        _sht.temp_offset = v["temp_offset"] | 0.0f;
      } else if (!strcmp(tp, T_SGP30)) {
        _sgp.enabled = v[T_enabled] | false;
        _sgp.descr = (const char*)(v[T_descr] | "воздух");
        _sgp.rate = v[T_publish_rate] | 10;
        _sgp.stream = v[T_destination] | 0;
      } else if (!strcmp(tp, T_RTC)) {
        _rtc_enabled = v[T_enabled] | false;
        _rtc_model = v[T_model] | 1;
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

    _sht.enabled = cfg["sht_enabled"] | false;
    _sht.model = cfg["sht_model"] | 5;
    if (_sht.model > 5) _sht.model = 5;
    _sht.descr = getStr(cfg["sht_descr"], "Комната");
    _sht.rate = cfg["sht_rate"] | 30;
    _sht.stream = cfg["sht_stream"] | 0;
    _sht.temp_offset = cfg["sht_toff"] | 0.0f;

    _sgp.enabled = cfg["sgp_enabled"] | false;
    _sgp.descr = getStr(cfg["sgp_descr"], "воздух");
    _sgp.rate = cfg["sgp_rate"] | 10;
    _sgp.stream = cfg["sgp_stream"] | 0;

    _rtc_enabled = cfg["rtc_enabled"] | false;
    _rtc_model = cfg["rtc_model"] | 1;
    if (_rtc_model < 1 || _rtc_model > 3) _rtc_model = 1;
    _rtc_descr = getStr(cfg["rtc_descr"], "RTC Clock");
  }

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
    o["temp_offset"] = slot.temp_offset;
    if (with_model) o[T_model] = model;
    s->load_cfg(o);
    if (s->init())
      _sensors.emplace_back(std::move(s));
    else
      LOGW(T_sensors, printf, "%s init failed\n", type);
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
    s->load_cfg(o);
    if (s->init())
      _sensors.emplace_back(std::move(s));
    else
      LOGW(T_sensors, println, "RTC init failed");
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

  o["sht_enabled"] = _sht.enabled;
  o["sht_model"] = _sht.model;
  o["sht_descr"] = _sht.descr;
  o["sht_rate"] = _sht.rate;
  o["sht_stream"] = _sht.stream;
  o["sht_toff"] = _sht.temp_offset;

  o["sgp_enabled"] = _sgp.enabled;
  o["sgp_descr"] = _sgp.descr;
  o["sgp_rate"] = _sgp.rate;
  o["sgp_stream"] = _sgp.stream;

  o["rtc_enabled"] = _rtc_enabled;
  o["rtc_model"] = _rtc_model;
  o["rtc_descr"] = _rtc_descr;
}

void SensorManager::start(){
  // enable periodic poll
  enable();
};

void SensorManager::stop(){
  disable();
};

void SensorManager::_poll_sensors(){
  //LOGV(T_sensors, println, "SM poll");
  for (auto &s : _sensors){
    if (s->getState())
      s->run();
  }
}



// **************************************
/*
// Update string with sensor's data
bool SensorManager::getFormattedValues(String &str){
  char sensorstr[SENSOR_DATA_BUFSIZE];
  getFormattedValues(sensorstr);

  str = sensorstr;

  if (!issgp)
    return true;

  // add air quality
  readsgp30(co2, tvoc, temp, humidity);
  str += " CO2:";
  str += co2;
  str += " ppm, tvoc:";
  str += tvoc;
  str += " ppb";

  return true;
}

*/
/*
void SensorManager::getSensorModel(String &str){
  str = F("SensorManager: ");
  str += sensor_types[(uint8_t)_bosch_model];
  if (issgp)
    str += F(", SGP30");
}

void SensorManager::sgp30poll(){
  if (!issgp)
    return;
  sgp30.measureAirQuality(); 
}

void SensorManager::readsgp30(uint16_t &co2, uint16_t &tvoc, float rh, float t){
  if (!issgp)
    return;
  // read current values
  co2 = sgp30.CO2;
  tvoc = sgp30.TVOC;

  // Update sensor with humi data
  //Convert relative humidity to absolute humidity
  double absHumidity = RHtoAbsolute(rh, t);
  //Convert the double type humidity to a fixed point 8.8bit number
  uint16_t sensHumidity = doubleToFixedPoint(absHumidity);
  sgp30.setHumidity(sensHumidity);
}
*/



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
}

bool Sensor_Bosch::init(){
  online = false;
  if (!_bosch.begin()){
    LOGE(T_sensors, println, "bosch BMx init err!");
    return false;
  }

  switch(_bosch.chipModel()){
    case BME280::ChipModel_BME280:
      stype = sensor_t::bosch_bme;
      LOGI(T_sensors, println, "Found BME280");
      break;

    case BME280::ChipModel_BMP280:
      LOGI(T_sensors, println, "Found BMP280");
      stype = sensor_t::bosch_bmp;
      break;

    default:
      LOGW(T_sensors, println, "No Bosch BMx found!");
      return false;
  }
  online = true;
  return online;
}

void Sensor_Bosch::poll(){
  //LOGV(T_sensors, println, "BMx poll");
  _bosch.read(pressure, temp, humidity, BME280::TempUnit_Celsius, BME280::PresUnit_torr);
  temp += temp_offset;
  auto scroller = zookeeper.getModulePtr(T_txtscroll);

  // no text destination available
  if (!scroller)
    return;

  std::string buffer = descr;
  buffer += std::format(" Температура: {:.1f}°С, Атмосферное давление: {:.1f}mmHg", temp, pressure);
  if (stype == sensor_t::bosch_bme)
    buffer += std::format(", Влажность: {:.1f}%", humidity);

  TextMessage m(std::move(buffer), 1 /* cnt */, 0 /* interval */, 0 /* duration*/, message_id);
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m), scroller_id);
}


// ======= SGP30 gas sensor
void Sensor_SGP::load_cfg(JsonVariantConst cfg){
  descr = cfg[T_descr].as<const char*>();
  poll_rate = 1;
  _pub_rate = cfg[T_publish_rate] | SENSOR_UPD_PERIOD;
  scroller_id = cfg[T_destination];
}

bool Sensor_SGP::init(){
  online = false;
  if (!_sensor.begin()){
    LOGE(T_sensors, println, "SGP30 init err!");
    return false;
  }
  _sensor.initAirQuality();
  online = true;
  return online;
}

void Sensor_SGP::poll(){
  _sensor.measureAirQuality();

  uint32_t now = millis();
  if (now - last_pub_tstamp < 1000 * _pub_rate){
    return;
  }

  last_pub_tstamp = now;

  auto scroller = zookeeper.getModulePtr(T_txtscroll);
  // no text destination available
  if (!scroller)
    return;
  // todo: need to feed sensor with data from temp/humi sensor if that one is available
  std::string buffer = descr;
  buffer += std::format(" eCO2: {}ppm, TVOC: {}ppb", _sensor.CO2, _sensor.TVOC);

  TextMessage m(std::move(buffer), 1 /* cnt */, 0 /* interval */, 0 /* duration*/, message_id);
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m), scroller_id);
}


// ======= SHT/Sixx sensor
void Sensor_SiSHT::load_cfg(JsonVariantConst cfg){
  descr = cfg[T_descr].as<const char*>();
  poll_rate = cfg[T_publish_rate] | SENSOR_UPD_PERIOD;
  scroller_id = cfg[T_destination];
  _sensor_model = cfg[T_model] | 0;
  temp_offset = cfg["temp_offset"] | 0.0f;
}

bool Sensor_SiSHT::init(){
  online = false;

  if (_sensor_model == 5){
    // Auto-detect HTU2x / SHT2x / Si700x / Si701x / Si702x.
    // 0x40 is shared by HTU2x, SHT2x, Si700x and Si702x; 0x41 is Si701x.
    _sensor.setType(SI702x_SENSOR);
    if (_sensor.begin()){
      uint16_t id = _sensor.readDeviceID();
      if (id == 21) {
        _sensor_model = SHT2x_SENSOR;   // SHT2x timings are safe for HTU2x too
        _sensor.setType(SHT2x_SENSOR);
      } else {
        _sensor_model = SI702x_SENSOR;  // Si700x / Si7013 / Si702x at 0x40
        _sensor.setType(SI702x_SENSOR);
      }
      if (_sensor.begin()){
        LOGI(T_sensors, printf, "Auto-detected HTU/SHT/Si70xx id=%u, model=%u\n", id, _sensor_model);
        online = true;
        return true;
      }
    }
    _sensor.setType(SI701x_SENSOR);
    if (_sensor.begin()){
      uint16_t id = _sensor.readDeviceID();
      _sensor_model = SI701x_SENSOR;
      _sensor.begin();
      LOGI(T_sensors, printf, "Auto-detected Si701x id=%u\n", id);
      online = true;
      return true;
    }
    LOGE(T_sensors, println, "HTU/SHT/Si70xx auto-detect failed");
    return false;
  }

  switch(_sensor_model){
    case 1:
      _sensor.setType(SHT2x_SENSOR);
      break;
    case 2:
      _sensor.setType(SI700x_SENSOR);
      break;
    case 3:
      _sensor.setType(SI701x_SENSOR);
      break;
    case 4:
      _sensor.setType(SI702x_SENSOR);
      break;
    default:
      _sensor.setType(HTU2xD_SENSOR);
  }

  if (!_sensor.begin()){
    LOGE(T_sensors, println, "SHT/Sixx init err!");
    return false;
  }

  online = true;
  return online;
}

void Sensor_SiSHT::poll(){
  humidity = _sensor.readHumidity();

  if (_sensor_model > 1 ) // Si70xx has ability to get temp from previous humi reading
    temp = _sensor.readTemperature(READ_TEMP_AFTER_RH);
  else
    temp = _sensor.readTemperature();
  temp += temp_offset;

  //LOGV(T_sensors, println, "BMx poll");
  auto scroller = zookeeper.getModulePtr(T_txtscroll);

  // no text destination available
  if (!scroller)
    return;

  std::string buffer = descr;
  buffer += std::format(" Температура: {:.1f}°С, Влажность: {:.1f}%", temp, humidity);

  TextMessage m(std::move(buffer), 1 /* cnt */, 0 /* interval */, 0 /* duration*/, message_id);
  
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m), scroller_id);
}
