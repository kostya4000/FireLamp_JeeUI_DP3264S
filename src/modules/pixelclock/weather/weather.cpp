/*
 * AnimatedPixelClock - Weather Module (OpenWeatherMap)
 *
 * Fetches current conditions and the 5-day / 3-hour forecast from
 * openweathermap.org in a short-lived FreeRTOS task on core 0. API key and
 * city id are read from the FireLamp weather service module config
 * (/modules.json -> weather -> apikey / cityid).
 *
 * Results are copied into `published` under a spinlock; the render loop takes
 * snapshots via getWeather().
 */

#include "weather.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <math.h>
#include <stdlib.h>
#include <time.h>

#include "../config/config.h"
#include "embuifs.hpp"
#include "char_const.h"
#include "log.h"

#define WEATHER_FETCH_INTERVAL_MS (10UL * 60UL * 1000UL)
#define WEATHER_RETRY_INTERVAL_MS (60UL * 1000UL)
#define WEATHER_IDLE_POLL_MS 5000UL
#define WEATHER_TASK_STACK 12288
#define WEATHER_MAX_FC 48

static WeatherData published = {};
static portMUX_TYPE weatherMux = portMUX_INITIALIZER_UNLOCKED;

static volatile bool fetchBusy = false;
static volatile bool fetchKick = false;
static volatile bool weatherScreenActive = false;
static volatile unsigned long waitFromMs = 0;
static volatile unsigned long waitMs = 0;

// OpenWeatherMap credentials from the "weather service" module config.
static bool _cfgLoaded = false;
static bool _apiOk = false;
static String _apiKey;
static uint32_t _cityId = 0;

static void loadApiConfig() {
  _apiKey = "";
  _cityId = 0;

  // OpenWeather credentials live in the weather service module profile file:
  // /weather.json -> profiles[last_profile].cfg.{apikey,cityid}
  JsonDocument doc;
  DeserializationError err = embuifs::deserializeFile(doc, "/weather.json");
  if (!err) {
    auto takeCfg = [](JsonVariantConst c) -> bool {
      if (c.isNull()) return false;
      const char* key = c[T_apikey] | "";
      uint32_t cid = c[T_cityid] | 0u;
      if (!key || !*key || !cid) return false;
      _apiKey = key;
      _cityId = cid;
      return true;
    };
    JsonArray profiles = doc[T_profiles].as<JsonArray>();
    int idx = doc[T_last_profile] | 0;
    bool ok = false;
    if (profiles && idx >= 0 && idx < (int)profiles.size())
      ok = takeCfg(profiles[idx][T_cfg]);
    if (!ok) {
      for (JsonVariant p : profiles) {
        if (takeCfg(p[T_cfg])) { ok = true; break; }
      }
    }
  }
  _apiOk = _apiKey.length() > 0 && _cityId > 0;
  _cfgLoaded = true;
}

bool weatherConfigured() {
  return settings.weatherEnabled && _apiOk;
}

static bool weatherOnScreen() {
  return weatherScreenActive;
}

WeatherData getWeather() {
  portENTER_CRITICAL(&weatherMux);
  WeatherData copy = published;
  portEXIT_CRITICAL(&weatherMux);
  return copy;
}

WeatherIconKind weatherIconFromCode(int code) {
  if (code == 0) return WICON_SUN;
  if (code <= 2) return WICON_PARTCLOUD;
  if (code == 3) return WICON_CLOUD;
  if (code == 45 || code == 48) return WICON_FOG;
  if (code >= 71 && code <= 77) return WICON_SNOW;
  if (code == 85 || code == 86) return WICON_SNOW;
  if (code >= 95) return WICON_STORM;
  return WICON_RAIN;
}

// OpenWeatherMap condition id -> WMO-like code used by the icon renderer.
static int owmToWmo(int id) {
  if (id >= 200 && id < 300) return 95;             // thunderstorm
  if (id >= 300 && id < 400) {                      // drizzle
    if (id == 300 || id == 301) return 51;
    if (id == 302 || id == 312 || id == 314 || id == 321) return 55;
    return 53;
  }
  if (id >= 500 && id < 600) {                      // rain
    if (id == 500) return 61;
    if (id == 501) return 63;
    if (id >= 502 && id <= 504) return 65;
    if (id == 511) return 66;
    if (id >= 520 && id <= 524) return id == 520 ? 80 : (id == 521 ? 81 : 82);
    if (id == 531) return 80;
    return 63;
  }
  if (id >= 600 && id < 700) {                      // snow
    if (id == 600 || id == 601) return 71;
    if (id == 602) return 75;
    if (id == 611 || id == 612 || id == 613) return 66;  // sleet
    if (id >= 615 && id <= 617) return 73;
    if (id == 620 || id == 621) return 73;
    if (id == 622) return 75;
    return 71;
  }
  if (id >= 700 && id < 800) {                      // atmosphere
    if (id == 771 || id == 781) return 95;          // squall / tornado
    return 45;
  }
  if (id == 800) return 0;                          // clear sky
  if (id == 801) return 1;                          // few clouds
  if (id == 802) return 2;                          // scattered clouds
  if (id == 803 || id == 804) return 3;             // broken / overcast
  return 3;
}

static bool fetchJson(const String& url, JsonDocument& doc, JsonDocument* filter) {
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(url)) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    LOGW(T_Main, printf, "Weather HTTP %d\n", code);
    http.end();
    return false;
  }
  DeserializationError err;
  if (filter)
    err = deserializeJson(doc, *http.getStreamPtr(), DeserializationOption::Filter(*filter));
  else
    err = deserializeJson(doc, *http.getStreamPtr());
  http.end();
  if (err) {
    LOGW(T_Main, printf, "Weather JSON error: %s\n", err.c_str());
    return false;
  }
  return true;
}

static void fmtLocalTime(time_t t, char out[6]) {
  if (t <= 0) {
    strcpy(out, "--:--");
    return;
  }
  struct tm tm;
  localtime_r(&t, &tm);
  snprintf(out, 6, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

static bool fetchWeather() {
  if (!_apiOk) return false;

  String key = _apiKey;
  uint32_t cid = _cityId;
  String base = String("http://api.openweathermap.org/data/2.5/");
  String suffix = String("?units=metric&lang=ru&id=") + String((unsigned long)cid) + "&APPID=" + key;
  String curUrl = base + "weather" + suffix;
  String fcUrl  = base + "forecast" + suffix;

  // Only request the fields the weather clock actually uses.
  JsonDocument curFilter;
  {
    JsonObject f = curFilter.to<JsonObject>();
    f["weather"][0]["id"] = true;
    f["main"]["temp"] = true;
    f["main"]["temp_min"] = true;
    f["main"]["temp_max"] = true;
    f["main"]["humidity"] = true;
    f["wind"]["speed"] = true;
    f["sys"]["sunrise"] = true;
    f["sys"]["sunset"] = true;
  }

  JsonDocument cur;
  if (!fetchJson(curUrl, cur, &curFilter)) return false;

  JsonObject c = cur.as<JsonObject>();
  int curOwm = c["weather"][0]["id"] | 800;
  float curTemp = c["main"]["temp"] | 0.0f;
  float curMin = c["main"]["temp_min"] | curTemp;
  float curMax = c["main"]["temp_max"] | curTemp;
  int curHum = c["main"]["humidity"] | 0;
  float curWindMs = c["wind"]["speed"] | 0.0f;

  WeatherData fresh = {};
  fresh.valid = true;
  fresh.tempC = curTemp;
  fresh.tempMinC = curMin;
  fresh.tempMaxC = curMax;
  fresh.humidity = curHum;
  fresh.windKmh = curWindMs * 3.6f;
  fresh.weatherCode = owmToWmo(curOwm);
  fresh.hourStart = -1;
  for (int i = 0; i < WEATHER_FORECAST_DAYS; ++i) {
    fresh.days[i].wday = -1;
    fresh.days[i].weatherCode = 3;
    fresh.days[i].precipChance = -1;
  }
  fmtLocalTime((time_t)(c["sys"]["sunrise"] | 0LL), fresh.sunrise);
  fmtLocalTime((time_t)(c["sys"]["sunset"] | 0LL), fresh.sunset);

  JsonDocument fcFilter;
  {
    JsonObject f = fcFilter.to<JsonObject>();
    f["list"][0]["dt"] = true;
    f["list"][0]["main"]["temp"] = true;
    f["list"][0]["main"]["temp_min"] = true;
    f["list"][0]["main"]["temp_max"] = true;
    f["list"][0]["weather"][0]["id"] = true;
    f["list"][0]["pop"] = true;
  }

  JsonDocument fc;
  if (fetchJson(fcUrl, fc, &fcFilter)) {
    time_t nowT = time(nullptr);
    struct tm nowTm;
    localtime_r(&nowT, &nowTm);

    static time_t ft[WEATHER_MAX_FC];
    static float ftemp[WEATHER_MAX_FC], ftmin[WEATHER_MAX_FC], ftmax[WEATHER_MAX_FC];
    static int fcode[WEATHER_MAX_FC], fpop[WEATHER_MAX_FC];
    int nf = 0;

    JsonArray list = fc["list"].as<JsonArray>();
    for (JsonObject e : list) {
      if (nf >= WEATHER_MAX_FC) break;
      time_t dt = (time_t)(e["dt"] | 0LL);
      if (!dt) continue;
      float t = e["main"]["temp"] | 0.0f;
      ft[nf] = dt;
      ftemp[nf] = t;
      ftmin[nf] = e["main"]["temp_min"] | t;
      ftmax[nf] = e["main"]["temp_max"] | t;
      fcode[nf] = owmToWmo(e["weather"][0]["id"] | curOwm);
      float pop = e["pop"] | -1.0f;
      fpop[nf] = pop >= 0.0f ? (int)lroundf(pop * 100.0f) : -1;
      ++nf;
    }

    if (nf > 0) {
      // Aggregate today's min/max and the next three days from 3-hour steps.
      float tminToday = curMin, tmaxToday = curMax;
      bool todayAny = false;
      struct DayAcc {
        int key;
        int8_t wday;
        float tmin, tmax;
        int pop;
        int code;
        int middayDist;
        int hour;
      } acc[WEATHER_FORECAST_DAYS];
      int na = 0;

      for (int i = 0; i < nf; ++i) {
        struct tm et;
        localtime_r(&ft[i], &et);
        bool sameDay = et.tm_year == nowTm.tm_year && et.tm_yday == nowTm.tm_yday;
        if (sameDay) {
          if (!todayAny) { tminToday = ftmin[i]; tmaxToday = ftmax[i]; todayAny = true; }
          else {
            tminToday = min(tminToday, ftmin[i]);
            tmaxToday = max(tmaxToday, ftmax[i]);
          }
          continue;
        }
        int key = et.tm_year * 400 + et.tm_yday;
        int j = -1;
        for (int k = 0; k < na; ++k)
          if (acc[k].key == key) { j = k; break; }
        if (j < 0) {
          if (na >= WEATHER_FORECAST_DAYS) continue;
          j = na++;
          acc[j].key = key;
          acc[j].wday = (int8_t)et.tm_wday;
          acc[j].tmin = ftmin[i];
          acc[j].tmax = ftmax[i];
          acc[j].pop = fpop[i];
          acc[j].code = fcode[i];
          acc[j].middayDist = abs(et.tm_hour - 12);
          acc[j].hour = et.tm_hour;
        } else {
          acc[j].tmin = min(acc[j].tmin, ftmin[i]);
          acc[j].tmax = max(acc[j].tmax, ftmax[i]);
          if (fpop[i] > acc[j].pop) acc[j].pop = fpop[i];
          int d = abs(et.tm_hour - 12);
          if (d < acc[j].middayDist) {
            acc[j].middayDist = d;
            acc[j].code = fcode[i];
            acc[j].hour = et.tm_hour;
          }
        }
      }
      if (todayAny) {
        fresh.tempMinC = tminToday;
        fresh.tempMaxC = tmaxToday;
      }
      for (int k = 0; k < na && k < WEATHER_FORECAST_DAYS; ++k) {
        fresh.days[k].wday = acc[k].wday;
        fresh.days[k].weatherCode = acc[k].code;
        fresh.days[k].tempMinC = acc[k].tmin;
        fresh.days[k].tempMaxC = acc[k].tmax;
        fresh.days[k].precipChance = acc[k].pop;
      }

      // Interpolate 3-hour steps into the next 12 hourly points.
      fresh.hourStart = (int8_t)nowTm.tm_hour;
      for (int i = 0; i < WEATHER_FORECAST_HOURS; ++i) {
        time_t target = nowT + (time_t)i * 3600;
        int idx = 0;
        while (idx < nf - 1 && ft[idx + 1] <= target) ++idx;
        float t;
        if (target <= ft[0]) t = ftemp[0];
        else if (target >= ft[nf - 1]) t = ftemp[nf - 1];
        else {
          time_t span = ft[idx + 1] - ft[idx];
          float frac = span > 0 ? (float)(target - ft[idx]) / (float)span : 0.0f;
          t = ftemp[idx] + (ftemp[idx + 1] - ftemp[idx]) * frac;
        }
        fresh.hourTempC[i] = t;
        int pi = target >= ft[nf - 1] ? nf - 1 : (idx + 1 < nf ? idx + 1 : idx);
        fresh.hourPrecip[i] = (int8_t)fpop[pi];
      }
    }
  } else {
    LOGW(T_Main, println, "Weather forecast fetch failed, using current only");
  }

  fresh.fetchedAt = millis();

  portENTER_CRITICAL(&weatherMux);
  published = fresh;
  portEXIT_CRITICAL(&weatherMux);

  LOGI(T_Main, printf, "Weather: %.1fC code %d (RH %d%%)\n",
       fresh.tempC, fresh.weatherCode, fresh.humidity);
  return true;
}

static void weatherFetchTask(void*) {
  bool ok = fetchWeather();
  waitFromMs = millis();
  waitMs = ok ? WEATHER_FETCH_INTERVAL_MS : WEATHER_RETRY_INTERVAL_MS;
  fetchBusy = false;
  vTaskDelete(nullptr);
}

void weatherLoop() {
  if (fetchBusy) return;
  const unsigned long now = millis();
  if (fetchKick) {
    fetchKick = false;
    _cfgLoaded = false;
    waitFromMs = millis();
    waitMs = 500;   // let the weather service config write settle, then fetch
  }
  if (!_cfgLoaded) loadApiConfig();
  if (now - waitFromMs < waitMs) return;
  if (!weatherConfigured() || !weatherOnScreen() || WiFi.status() != WL_CONNECTED) {
    waitFromMs = now;
    waitMs = WEATHER_IDLE_POLL_MS;
    return;
  }
  fetchBusy = true;
  if (xTaskCreatePinnedToCore(weatherFetchTask, "weather", WEATHER_TASK_STACK,
                              nullptr, 1, nullptr, 0) != pdPASS) {
    LOGW(T_Main, println, "Weather fetch task not started, retrying in a minute");
    fetchBusy = false;
    waitFromMs = now;
    waitMs = WEATHER_RETRY_INTERVAL_MS;
  }
}

void weatherSettingsChanged() {
  _cfgLoaded = false;
  fetchKick = true;
}

void weatherClockSetActive(bool active) {
  weatherScreenActive = active;
  if (active) weatherSettingsChanged();
}
