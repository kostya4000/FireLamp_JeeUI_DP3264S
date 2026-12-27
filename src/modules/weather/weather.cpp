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

static uint8_t weatherGlyphForWmo(int code, bool night, time_t t){
  // Glyph numbers verified against u8g2_font_unifont_t_weather:
  // 0x34/0x35 cloud (partly/overcast), 0x36 cloud+snowflakes, 0x37 drizzle,
  // 0x38 rain, 0x3A thunderstorm, 0x3B wind/fog, 0x3C tornado.
  if (code >= 95) return 0x3A;                  // thunderstorm
  if (code >= 51 && code <= 57) return 0x37;    // drizzle
  if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return 0x38; // rain
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return 0x36;  // snow
  if (code == 45 || code == 48) return 0x3B;    // fog / haze
  if (code == 0) {
    if (night) return moonPhaseGlyph(t);
    return 0x2E;                               // clear sun
  }
  if (code == 1 || code == 2) {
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
  bool has_owm = _weathercfg.apikey.length() && _weathercfg.city_id;
  bool has_loc = _weathercfg.city.length() || _weathercfg.lat != 0.0f || _weathercfg.lon != 0.0f;
  if (!has_owm && !has_loc) {
    LOGW(T_weather, println, "no weather credentials or fallback location set, disabling updates");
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

  LOGD(T_weather, printf, "update t: %lu\n", getInterval()/1000);

  WeatherConfig wc;
  wc.apikey = _weathercfg.apikey;
  wc.cityId = _weathercfg.city_id;
  wc.city = _weathercfg.city;
  wc.lat = _weathercfg.lat;
  wc.lon = _weathercfg.lon;
  wc.profile = (int)getCurrentProfileNum();

  WeatherData wx;
  bool ok = weatherFetch(wx, wc);

  // Remember coordinates/city learned from OpenWeatherMap (or geocoding) even
  // if the forecast request failed, so retries use the already known place.
  if (wc.updated) {
    _weathercfg.lat = wc.lat;
    _weathercfg.lon = wc.lon;
    _weathercfg.city = wc.city;
    weatherPersistConfig(wc);
  }

  if (!ok) {
    std::string m("Погода: сервис недоступен");
    LOGE(T_weather, println, m.c_str());
    TextMessage msg(std::move(m), 1, 0, 0, _msg_id);
    static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(msg), _scroller_id);

    if (_weathercfg.retry){
      setInterval(getInterval() + DEF_WEATHER_RETRY);
    } else {
      _weathercfg.retry = true;
      setInterval(DEF_WEATHER_RETRY);
    }
    return;
  }

  std::string pogoda;
  pogoda.reserve(160);
  pogoda += wx.location[0] ? wx.location : "Погода";
  pogoda += ": сейчас ";
  pogoda += wx.description[0] ? wx.description : "...";
  pogoda += ", Температура: ";
  int t = (int)lroundf(wx.tempC);
  if (t > 0)
    pogoda += "+";
  pogoda += std::to_string(t);

  pogoda += "°C, Влажность: ";
  pogoda += std::to_string(wx.humidity);
  pogoda += "%, Ветер: ";
  int deg = wx.windDeg;
  if( deg >22 && deg <=68 ) pogoda += "Северо-Восточный ";
  else if( deg >68 && deg <=112 ) pogoda += "Восточный ";
  else if( deg >112 && deg <=158 ) pogoda += "Юго-Восточный ";
  else if( deg >158 && deg <=202 ) pogoda += "Южный ";
  else if( deg >202 && deg <=248 ) pogoda += "Юго-Западный ";
  else if( deg >248 && deg <=292 ) pogoda += "Западный ";
  else if( deg >292 && deg <=338 ) pogoda += "Северо-Западный ";
  else pogoda += "Северный ";
  int wind = (int)lroundf(wx.windKmh / 3.6f);
  pogoda += std::to_string(wind);
  pogoda += " м/с";

  if (_show_sunrise){
    if (wx.sunrise[0] != '-') {
      pogoda += ", Восход: ";
      pogoda += wx.sunrise;
    }
    if (wx.sunset[0] != '-') {
      pogoda += ", Закат: ";
      pogoda += wx.sunset;
    }
  }

  LOGI(T_weather, println, pogoda.c_str());

  TextMessage m2(std::move(pogoda), _repeat_cnt, _repeat_interval, 0, _msg_id);
  static_cast<ModTextDisplay*>(scroller)->updateMSG(std::move(m2), _scroller_id);

  // Forecast icon (16x16 Unifont weather/moon glyph): +12h slot or tomorrow noon.
  if (_show_icon){
    time_t now_t = time(nullptr);
    bool time_ok = now_t >= 1700000000;
    time_t chosen_time = time_ok ? now_t + 12 * 3600 : now_t;
    int chosen_code = wx.hourCode[WEATHER_FORECAST_HOURS];
    bool chosen_night = wx.hourDay[WEATHER_FORECAST_HOURS] == 0;

    if (_icon_mode == 1){
      if (wx.days[0].wday >= 0)
        chosen_code = wx.days[0].weatherCode;
      else
        chosen_code = wx.weatherCode;
      chosen_night = false;
      if (time_ok) {
        struct tm tmr;
        localtime_r(&now_t, &tmr);
        tmr.tm_mday += 1;
        tmr.tm_hour = 12;
        tmr.tm_min = 0;
        tmr.tm_sec = 0;
        tmr.tm_isdst = -1;
        chosen_time = mktime(&tmr);
        if (chosen_time <= now_t)
          chosen_time = now_t + 12 * 3600;
      }
    }

    uint8_t glyph = weatherGlyphForWmo(chosen_code, chosen_night, chosen_time);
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

  _weathercfg.apikey = cfg[T_apikey].is<const char*>() ? cfg[T_apikey].as<const char*>() : "";

  _weathercfg.city = cfg["city"] | "";
  _weathercfg.lat = cfg["lat"] | 0.0f;
  _weathercfg.lon = cfg["lon"] | 0.0f;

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
  cfg["city"] = _weathercfg.city;
  cfg["lat"] = _weathercfg.lat;
  cfg["lon"] = _weathercfg.lon;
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

