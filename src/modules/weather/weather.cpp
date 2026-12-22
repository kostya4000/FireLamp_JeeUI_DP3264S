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

//#include <format>
#include "weather.hpp"
#include "components.hpp"
#include "modules/mod_textq.hpp"
#include "modules/pixelclock/weather/weather.h"
#include "HTTPClient.h"
#include <MD5Builder.h>
#include <math.h>
#include "EmbUI.h"
#include "log.h"

#define DEF_WEATHER_RETRY       5000

static constexpr const char* T_sunrise = "sunrise";

// 16x16 weather/moon glyph codes are ASCII positions 0x20..0x3C in
// u8g2_font_unifont_t_weather. Moon phase views are 0x21..0x28:
// full, waning gibbous, last quarter, waning crescent,
// new, waxing crescent, first quarter, waxing gibbous.
static uint8_t moonPhaseGlyph(time_t t){
  // Reference new moon: 2000-01-06 18:14 UTC
  constexpr double synodic_days = 29.530588853;
  double phase = fmod(((double)t - 947182440.0) / (synodic_days * 86400.0), 1.0);
  if (phase < 0) phase += 1.0;
  static const uint8_t phase_glyphs[8] = {0x25, 0x26, 0x27, 0x28, 0x21, 0x22, 0x23, 0x24};
  int idx = ((int)floor(phase * 8.0 + 0.5)) & 7;
  return phase_glyphs[idx];
}

static uint8_t weatherGlyphForOwm(int id, bool night, time_t t){
  // Glyph numbers verified against u8g2_font_unifont_t_weather:
  // 0x34/0x35 cloud (partly/overcast), 0x36 cloud+snowflakes, 0x37 drizzle,
  // 0x38 rain, 0x3A thunderstorm, 0x3B wind/fog, 0x3C tornado.
  // 0x39 is NOT snow: it is the single lightning/hail glyph, which made
  // winter snow show a storm icon.
  if (id >= 200 && id < 300) return 0x3A;      // thunderstorm
  if (id >= 300 && id < 400) return 0x37;      // drizzle
  if (id >= 500 && id < 600) return 0x38;      // rain
  if (id >= 600 && id < 700) return 0x36;      // snow (cloud + snowflakes)
  if (id >= 700 && id < 800) {
    if (id == 781) return 0x3C;                // tornado
    return 0x3B;                               // fog / haze / wind
  }
  if (id == 800) {
    if (night) return moonPhaseGlyph(t);
    return 0x2E;                               // clear sun
  }
  if (id == 801 || id == 802) {
    if (night) return moonPhaseGlyph(t);
    return 0x34;                               // sun behind cloud
  }
  return 0x35;                                 // overcast cloud (no snow/rain)
}


ModWeatherSource::ModWeatherSource() : GenericModuleProfiles(T_weather), _msg_id(random()){
  //esp_event_handler_instance_register_with(evt::get_hndlr(), LAMP_CHANGE_EVENTS, ESP_EVENT_ANY_ID, TextScrollerWgdt::_event_hndlr, this, &_hdlr_lmp_change_evt);
  //esp_event_handler_instance_register_with(evt::get_hndlr(), LAMP_STATE_EVENTS, ESP_EVENT_ANY_ID, TextScrollerWgdt::_event_hndlr, this, &_hdlr_lmp_state_evt);

  set( 5000, TASK_FOREVER, [this](){ _getOpenWeather(); } );
  ts.addTask(*this);
}

ModWeatherSource::~ModWeatherSource(){
  ts.deleteTask(*this);
}

void ModWeatherSource::_getOpenWeather(){
  //LOGD(T_weather, println, "check OpenWeather");
  // no API key, city - no weather updates
  if (!_weathercfg.apikey.length() || !_weathercfg.city_id) {
    LOGW(T_weather, println, "no OpenWeather API key set, disabling updates");
    disable();
    return;
  }
  
  // no WiFi connection - skip update
  if (!WiFi.isConnected()){
    LOGW(T_weather, println, "no WiFi conn");
    return;
  }

  auto scroller = zookeeper.getModulePtr(T_txtscroll);
  if (!scroller){
    LOGW(T_weather, println, "no TextQ instance");
    return;
  }

  // http://api.openweathermap.org/data/2.5/weather?id=1850147&units=metric&lang=ru&APPID=your_API_KEY>
  String url;
  url.reserve(128);
  url += "http://api.openweathermap.org/data/2.5/weather?units=metric&lang=ru&id=";
  url += _weathercfg.city_id;
  url += "&APPID=";
  url += _weathercfg.apikey.c_str();

  LOGD(T_weather, printf, "update t: %lu\n", getInterval()/1000);

  //  TextMessage m1("Обновление погоды");
  //  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m1), _scroller_id);

  HTTPClient http;
  http.begin(url.c_str());
  LOGV(T_weather, printf, "fetch: %s\n", url.c_str());
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    std::string m("Weather HTTP code:");
    m += std::to_string(code);
    LOGE(T_txtscroll, println, m.c_str());

    // report error
    TextMessage msg(std::move(m), 1, 0, 0, _msg_id);
    static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(msg), _scroller_id);

    // some HTTP error
    if (_weathercfg.retry){
      setInterval(getInterval() + DEF_WEATHER_RETRY);
    } else {
      _weathercfg.retry = true;
      setInterval(DEF_WEATHER_RETRY);
    }
    return;
  }

  JsonDocument doc;
  if ( deserializeJson(doc, *http.getStreamPtr()) != DeserializationError::Ok ){
    LOGI(T_weather, println, "Ошибка разбора JSON ответа");
    LOGD(T_weather, println, http.getString().c_str());
   return;
  }
  http.end();

  std::string pogoda;
  pogoda.reserve(128);
  pogoda += doc[T_name].as<const char*>();
  pogoda += ": сейчас ";
  pogoda += doc[T_weather][0][T_description].as<const char*>();
  pogoda += ", ";

// Температура
  pogoda += "Температура: ";
  int t = int(doc[P_main]["temp"].as<float>() + 0.5);
  if (t > 0)
    pogoda += "+";
  pogoda += std::to_string(t);

// Влажность
  pogoda += "°C, Влажность: ";
  pogoda += std::to_string(doc[P_main]["humidity"].as<int>());
// Ветер
  pogoda += "%, Ветер: ";
  int deg = doc["wind"]["deg"];
  if( deg >22 && deg <=68 ) pogoda += "Северо-Восточный ";
  else if( deg >68 && deg <=112 ) pogoda += "Восточный ";
  else if( deg >112 && deg <=158 ) pogoda += "Юго-Восточный ";
  else if( deg >158 && deg <=202 ) pogoda += "Южный ";
  else if( deg >202 && deg <=248 ) pogoda += "Юго-Западный ";
  else if( deg >248 && deg <=292 ) pogoda += "Западный ";
  else if( deg >292 && deg <=338 ) pogoda += "Северо-Западный ";
  else pogoda += "Северный ";
  int wind = int(doc["wind"][T_speed].as<float>() + 0.5);
  pogoda += std::to_string(wind);
  pogoda += " м/с";

  // sunrise/sunset
  if (_show_sunrise){
    // здесь баг - значения рассвета/заката передаются в UTC, если погода запрошена для локации не совпадающей
    // с текущей временной зоной, значения будут неверные. Нужно высчитывать смещение временной зоны переданной вместе с данными 
    pogoda += ", Восход: ";
    time_t sun = doc["sys"]["sunrise"].as<uint32_t>();
    pogoda += std::to_string(localtime(&sun)->tm_hour);
    pogoda += ":";
    if (localtime(&sun)->tm_min < 10)
      pogoda += static_cast<char>(0x30);  // '0'
    pogoda += std::to_string(localtime(&sun)->tm_min);

    pogoda += ", Закат: ";
    sun = doc["sys"]["sunset"].as<uint32_t>();
    pogoda += std::to_string(localtime(&sun)->tm_hour);
    pogoda += ":";
    if (localtime(&sun)->tm_min < 10)
      pogoda += static_cast<char>(0x30);  // '0'
    pogoda += std::to_string(localtime(&sun)->tm_min);
  }

  LOGI(T_weather, println, pogoda.c_str());

  // update message
  TextMessage m2(std::move(pogoda), _repeat_cnt, _repeat_interval, 0, _msg_id);
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m2), _scroller_id);

  // Forecast icon (16x16 Unifont weather/moon glyph): nearest forecast slot
  // to now + 12h, or to local tomorrow noon when _icon_mode == 1.
  if (_show_icon){
    time_t now_t = time(nullptr);
    bool time_ok = now_t >= 1700000000;
    time_t target = 0;
    if (time_ok){
      if (_icon_mode == 1){
        struct tm tmr;
        localtime_r(&now_t, &tmr);
        tmr.tm_mday += 1;
        tmr.tm_hour = 12;
        tmr.tm_min = 0;
        tmr.tm_sec = 0;
        tmr.tm_isdst = -1;
        target = mktime(&tmr);
        if (target <= now_t)
          target = now_t + 24 * 3600;
      } else {
        target = now_t + 12 * 3600;
      }
    }
    int chosen_id = doc["weather"][0]["id"] | 800;
    bool chosen_night = false;
    time_t chosen_time = time_ok ? target : now_t;
    bool have_fc = false;

    String furl;
    furl.reserve(128);
    furl += "http://api.openweathermap.org/data/2.5/forecast?units=metric&lang=ru&id=";
    furl += _weathercfg.city_id;
    furl += "&APPID=";
    furl += _weathercfg.apikey.c_str();

    HTTPClient fhttp;
    fhttp.setTimeout(8000);
    if (fhttp.begin(furl)){
      int fcode = fhttp.GET();
      if (fcode == HTTP_CODE_OK){
        JsonDocument filt;
        JsonObject fl = filt.to<JsonObject>();
        fl["list"][0]["dt"] = true;
        fl["list"][0]["weather"][0]["id"] = true;
        fl["list"][0]["sys"]["pod"] = true;
        JsonDocument fdoc;
        if (deserializeJson(fdoc, *fhttp.getStreamPtr(), DeserializationOption::Filter(filt)) == DeserializationError::Ok){
          long long best = 0;
          for (JsonObject e : fdoc["list"].as<JsonArray>()){
            time_t dt = (time_t)(e["dt"] | 0LL);
            int owm = e["weather"][0]["id"] | 800;
            const char* pod = e["sys"]["pod"] | "d";
            long long d = (long long)dt - (long long)target;
            if (d < 0) d = -d;
            if (!have_fc || d < best){
              best = d;
              chosen_id = owm;
              chosen_night = (pod && *pod == 'n');
              chosen_time = time_ok ? target : (dt ? dt : now_t);
              have_fc = true;
            }
          }
        }
      }
      fhttp.end();
    }

    if (!have_fc){
      // Fallback: use current conditions and day/night from sunrise/sunset
      chosen_id = doc["weather"][0]["id"] | 800;
      time_t rise = (time_t)(doc["sys"]["sunrise"] | 0LL);
      time_t set  = (time_t)(doc["sys"]["sunset"] | 0LL);
      if (time_ok && rise > 0 && set > rise)
        chosen_night = (now_t < rise || now_t >= set);
    }

    uint8_t glyph = weatherGlyphForOwm(chosen_id, chosen_night, chosen_time);
    TextMessage im;
    im.icon = glyph;
    im.msg = " ";
    im.cnt = -1;
    im.interval = 0;
    im.duration = -1;
    im.id = _msg_id ^ 0x49434F4Eu;
    static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(im), _icon_stream);
  }

  // reset update timer
  _weathercfg.retry = false;
  setInterval(_weathercfg.refresh);
}

void ModWeatherSource::load_cfg(JsonVariantConst cfg){
  LOGD(T_weather, println, "Configure weather source");

  _weathercfg.city_id = cfg[T_cityid].as<unsigned>();

  if (cfg[T_apikey].is<const char*>())
    _weathercfg.apikey =  cfg[T_apikey].as<const char*>();

  _weathercfg.refresh = (cfg[T_refresh] | 1) * 3600000;

  _scroller_id = cfg[T_destination];
  _repeat_cnt = cfg[T_repeat] | -1;
  _repeat_interval = cfg[T_interval];

  // formatting
  _show_sunrise = cfg[T_sunrise];
  _show_icon = cfg["show_icon"] | _show_icon;
  int im = cfg["icon_mode"] | _icon_mode;
  if (im < 0) im = 0;
  if (im > 1) im = 1;
  _icon_mode = (uint8_t)im;
  int ics = cfg["icon_stream"] | _icon_stream;
  if (ics < 0) ics = 0;
  if (ics > 255) ics = 255;
  _icon_stream = (uint8_t)ics;

  // weather update
  weatherSettingsChanged();
  enableIfNot();
  forceNextIteration();
}

void ModWeatherSource::generate_cfg(JsonVariant cfg) const {
  cfg.clear();

  // weather
  cfg[T_cityid] =  _weathercfg.city_id;
  if (_weathercfg.apikey.length())
    cfg[T_apikey] =  _weathercfg.apikey;
  cfg[T_refresh] = _weathercfg.refresh / 3600000;   // ms in hr
  cfg[T_destination] = _scroller_id;

  cfg[T_repeat] = _repeat_cnt;
  cfg[T_interval] = _repeat_interval;

  // formatting
  cfg[T_sunrise] = _show_sunrise;
  cfg["show_icon"] = _show_icon;
  cfg["icon_mode"] = _icon_mode;
  cfg["icon_stream"] = _icon_stream;
}


// NarodMon

ModNarodMonSource::ModNarodMonSource() : GenericModule(T_narodmon, false){
  _msg_id = std::rand();

  MD5Builder md5;
  md5.begin();
  md5.add(embui.macid());
  md5.calculate();
  _sourceCfg.uuid = md5.toString();

  set( 5000, TASK_FOREVER, [this](){ getData(); } );
  ts.addTask(*this);
}

ModNarodMonSource::~ModNarodMonSource(){
  ts.deleteTask(*this);
}

void ModNarodMonSource::load_cfg(JsonVariantConst cfg){
  LOGD(T_narodmon, println, "Configure NarodMon source");

  if (cfg[T_apikey].is<const char*>())
    _sourceCfg.apikey =  cfg[T_apikey].as<const char*>();

  if (cfg[T_sensor_id].is<const char*>())
    _sourceCfg.sensorid =  cfg[T_sensor_id].as<const char*>();

  if (cfg[P_lang].is<const char*>())
    _sourceCfg.lang =  cfg[P_lang].as<const char*>();

  _sourceCfg.refresh = (cfg[T_refresh] | 10) * 60000;

  _scroller_id = cfg[T_destination];
  _repeat_cnt = cfg[T_repeat] | -1;
  _repeat_interval = cfg[T_interval];

  // weather update
  enableIfNot();
  forceNextIteration();
}

void ModNarodMonSource::generate_cfg(JsonVariant cfg) const {
  cfg.clear();

  if (_sourceCfg.apikey.length())
    cfg[T_apikey] =  _sourceCfg.apikey;

  cfg[T_sensor_id] =  _sourceCfg.sensorid;
  cfg[T_refresh] = _sourceCfg.refresh / 60000;   // ms in min

  cfg[T_destination] = _scroller_id;
  cfg[T_repeat] = _repeat_cnt;
  cfg[T_interval] = _repeat_interval;
}

void ModNarodMonSource::getData(){
  // no API key - no weather updates
  if (!_sourceCfg.apikey.length()) {
    LOGW(T_narodmon, println, "API key not set, disabling updates");
    disable();
    return;
  }
  
  // no WiFi connection - skip update
  if (!WiFi.isConnected()){
    LOGW(T_narodmon, println, "no WiFi conn");
    return;
  }

  auto scroller = zookeeper.getModulePtr(T_txtscroll);
  // no text destination available
  if (!scroller){
    LOGW(T_narodmon, println, "no TextQ instance");
    return;
  }

  //TextMessage m1("Обновление NarodMon");
  //static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m1), _scroller_id);

  JsonDocument doc;
  JsonObject o = doc.to<JsonObject>();

  o[T_cmd] = "sensorsOnDevice";
  o["api_key"] = _sourceCfg.apikey;
  o["uuid"] = _sourceCfg.uuid;
  o[P_id] = _sourceCfg.sensorid;
  o[P_lang] = _sourceCfg.lang;

  std::string buffer;
  serializeJson(doc, buffer);

  LOGD(T_narodmon, printf, "update t:%lu\n", getInterval()/1000);

  HTTPClient http;
  http.begin("http://narodmon.ru/api");
  http.addHeader(asyncsrv::T_Content_Type, asyncsrv::T_application_json);
  //LOGV(T_weather, printf, "fetch: %s\n", url.c_str());

  int code = http.POST((uint8_t*)buffer.c_str(), buffer.length());
  if (code != HTTP_CODE_OK) {
    buffer = "NarodMon HTTP code:";
    buffer += std::to_string(code);
    LOGE(T_narodmon, println, buffer.c_str());

    // report error
    TextMessage msg(std::move(buffer), 1, 0, 0, _msg_id);
    static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(msg), _scroller_id);

    // some HTTP error
    if (_retry){
      setInterval(getInterval() + DEF_WEATHER_RETRY);
    } else {
      _retry = true;
      setInterval(DEF_WEATHER_RETRY);
    }
    return;
  }

  if ( deserializeJson(doc, *http.getStreamPtr()) != DeserializationError::Ok ) { 
    LOGW(T_narodmon, println, "JSON parse err");
    LOGD(T_narodmon, println, http.getString().c_str());
    return;
  }
  http.end();

  buffer.clear();
  buffer += doc[T_name].as<const char*>();
  buffer += (char)0x20; // space

  JsonArray arr = doc[T_sensors];
  for (auto s: arr){
    buffer += s[T_name].as<const char*>();
    buffer += ": ";
    buffer += s[P_value].as<String>().c_str();
    buffer += s[T_unit].as<const char*>();
    buffer += ", ";
  }

  LOGI(T_narodmon, println, buffer.c_str());

  // update message
  TextMessage m2(std::move(buffer), _repeat_cnt, _repeat_interval, 0, _msg_id);
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m2), _scroller_id, true);

  // reset update timer
  _retry = false;
  setInterval(_sourceCfg.refresh);
}

