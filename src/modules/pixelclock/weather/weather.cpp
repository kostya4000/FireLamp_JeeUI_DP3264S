/*
 * AnimatedPixelClock - Weather Module
 *
 * Fetches weather in a short-lived FreeRTOS task on core 0. Provider chain:
 * OpenWeatherMap (when API key + city id are configured) -> weather_service
 * (static JSON by city slug or nearest city by coordinates) -> Open-Meteo.
 * Location fallback fields (lat/lon/city) can be entered in WebUI or are
 * learned automatically from a successful OpenWeatherMap response and stored
 * back into /weather.json.
 *
 * Results are copied into `published` under a spinlock; the render loop takes
 * snapshots via getWeather().
 */

#include "weather.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <limits.h>
#include <math.h>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../config/config.h"
#include "embuifs.hpp"
#include "char_const.h"
#include "log.h"

#define WEATHER_FETCH_INTERVAL_MS (10UL * 60UL * 1000UL)
#define WEATHER_RETRY_INTERVAL_MS (60UL * 1000UL)
#define WEATHER_IDLE_POLL_MS 5000UL
#define WEATHER_TASK_STACK 12288

static WeatherData published = {};
static portMUX_TYPE weatherMux = portMUX_INITIALIZER_UNLOCKED;

static volatile bool fetchBusy = false;
static volatile bool fetchKick = false;
static volatile bool weatherScreenActive = false;
static volatile unsigned long waitFromMs = 0;
static volatile unsigned long waitMs = 0;
static std::mutex weatherCfgMutex;


// Weather service profile loaded from /weather.json.
static bool _cfgLoaded = false;
static bool _apiOk = false;
static String _apiKey;
static String _city;
static uint32_t _cityId = 0;
static float _lat = 0.0f, _lon = 0.0f;
static int _profile = -1;

static void copyStr(char* dst, size_t n, const char* src) {
  if (!dst || !n) return;
  snprintf(dst, n, "%s", src ? src : "");
}

static float jnum(JsonVariantConst v) {
  if (v.isNull()) return 0.0f;
  if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    return s ? strtof(s, nullptr) : 0.0f;
  }
  return v.as<float>();
}

static int jint(JsonVariantConst v, int def = 0) {
  if (v.isNull()) return def;
  if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    return s ? atoi(s) : def;
  }
  return v.as<int>();
}

static String urlEncode(const String& in) {
  static const char hex[] = "0123456789ABCDEF";
  String out;
  out.reserve(in.length() * 3);
  for (size_t i = 0; i < in.length(); ++i) {
    uint8_t c = (uint8_t)in[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      out += (char)c;
    } else if (c == ' ') {
      out += '+';
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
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

static int parseHm(const char* s) {
  if (!s || strlen(s) < 5 || s[2] != ':') return -1;
  int h = (s[0] - '0') * 10 + (s[1] - '0');
  int m = (s[3] - '0') * 10 + (s[4] - '0');
  if (h < 0 || h > 23 || m < 0 || m > 59) return -1;
  return h * 60 + m;
}

static bool isNightAt(int minutes, int rise, int set) {
  if (rise < 0 || set < 0 || rise == set) return false;
  if (rise < set) return minutes < rise || minutes >= set;
  return minutes < rise && minutes >= set;
}

static void hmFromIso(const char* s, char out[6]) {
  if (s && strlen(s) >= 16 && s[10] == 'T') {
    memcpy(out, s + 11, 5);
    out[5] = 0;
  } else {
    strcpy(out, "--:--");
  }
}

static time_t parseIsoLocal(const char* s) {
  int y = 0, mo = 0, d = 0, h = 0, mi = 0;
  if (!s || sscanf(s, "%d-%d-%dT%d:%d", &y, &mo, &d, &h, &mi) != 5) return 0;
  struct tm t = {};
  t.tm_year = y - 1900;
  t.tm_mon = mo - 1;
  t.tm_mday = d;
  t.tm_hour = h;
  t.tm_min = mi;
  t.tm_isdst = -1;
  time_t x = mktime(&t);
  return x > 0 ? x : 0;
}

static bool parseYmd(const char* s, struct tm& t) {
  int y = 0, mo = 0, d = 0;
  if (!s || sscanf(s, "%d-%d-%d", &y, &mo, &d) != 3) return false;
  memset(&t, 0, sizeof(t));
  t.tm_year = y - 1900;
  t.tm_mon = mo - 1;
  t.tm_mday = d;
  t.tm_hour = 12;
  t.tm_isdst = -1;
  time_t x = mktime(&t);
  if (x <= 0) return false;
  localtime_r(&x, &t);
  return true;
}

static const char* wmoDescRu(int code) {
  if (code == 0) return "ясно";
  if (code <= 2) return "малооблачно";
  if (code == 3) return "облачно";
  if (code == 45 || code == 48) return "туман";
  if (code >= 51 && code <= 57) return "морось";
  if (code == 66 || code == 67) return "ледяной дождь";
  if (code >= 61 && code <= 65) return "дождь";
  if (code >= 80 && code <= 82) return "ливень";
  if (code >= 71 && code <= 77) return "снег";
  if (code == 85 || code == 86) return "снегопад";
  if (code >= 95) return "гроза";
  return "облачно";
}

// OpenWeatherMap condition id -> WMO weather code.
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
    if (id == 611 || id == 612 || id == 613) return 66;
    if (id >= 615 && id <= 617) return 73;
    if (id == 620 || id == 621) return 73;
    if (id == 622) return 75;
    return 71;
  }
  if (id >= 700 && id < 800) {                      // atmosphere
    if (id == 771 || id == 781) return 95;
    return 45;
  }
  if (id == 800) return 0;
  if (id == 801) return 1;
  if (id == 802) return 2;
  return 3;
}

static void initWeatherData(WeatherData& d) {
  memset(&d, 0, sizeof(d));
  strcpy(d.sunrise, "--:--");
  strcpy(d.sunset, "--:--");
  d.hourStart = -1;
  for (int i = 0; i < WEATHER_FORECAST_DAYS; ++i) {
    d.days[i].wday = -1;
    d.days[i].weatherCode = 3;
    d.days[i].precipChance = -1;
  }
  for (int i = 0; i < WEATHER_FORECAST_HOURS; ++i) d.hourPrecip[i] = -1;
  for (int i = 0; i < WEATHER_ICON_HOURS; ++i) d.hourCode[i] = -1;
}

// Fill hourly condition slots from current conditions when no hourly
// forecast was available; also supplies day/night for the +12h icon.
static void finalizeWeather(WeatherData& d, time_t nowT) {
  if (!d.description[0]) copyStr(d.description, sizeof(d.description), wmoDescRu(d.weatherCode));
  if (!d.location[0]) copyStr(d.location, sizeof(d.location), "Погода");
  int rise = parseHm(d.sunrise), set = parseHm(d.sunset);
  for (int i = 0; i < WEATHER_ICON_HOURS; ++i) {
    if (d.hourCode[i] < 0) {
      d.hourCode[i] = (int8_t)d.weatherCode;
      struct tm tt;
      time_t t = nowT + (time_t)i * 3600;
      localtime_r(&t, &tt);
      int minutes = tt.tm_hour * 60 + tt.tm_min;
      d.hourDay[i] = isNightAt(minutes, rise, set) ? 0 : 1;
    }
  }
}

static bool httpGetJson(const String& url, JsonDocument& doc, JsonDocument* filter, int timeout) {
  HTTPClient http;
  http.setTimeout(timeout);
  if (!http.begin(url)) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    LOGW(T_Main, printf, "Weather HTTP %d\n", code);
    http.end();
    return false;
  }
  // HTTPClient's raw stream keeps chunked transfer framing (Cloudflare/githack
  // answers with Transfer-Encoding: chunked), so decode via getString() first.
  String payload = http.getString();
  http.end();
  DeserializationError err;
  if (filter)
    err = deserializeJson(doc, payload, DeserializationOption::Filter(*filter));
  else
    err = deserializeJson(doc, payload);
  if (err) {
    LOGW(T_Main, printf, "Weather JSON error: %s\n", err.c_str());
    return false;
  }
  return true;
}

bool weatherLoadConfig(WeatherConfig& cfg) {
  std::lock_guard<std::mutex> lock(weatherCfgMutex);
  cfg = WeatherConfig();
  JsonDocument doc;
  DeserializationError err = embuifs::deserializeFile(doc, "/weather.json");
  if (err) return false;

  JsonArray profiles = doc[T_profiles].as<JsonArray>();
  int idx = doc[T_last_profile] | 0;
  auto takeCfg = [&](JsonVariantConst c, int prof) -> bool {
    if (c.isNull()) return false;
    const char* key = c[T_apikey] | "";
    uint32_t cid = c[T_cityid] | 0u;
    const char* city = c["city"] | "";
    float lat = c["lat"] | 0.0f;
    float lon = c["lon"] | 0.0f;
    if ((!key || !*key || !cid) && !(city && *city) && lat == 0.0f && lon == 0.0f)
      return false;
    cfg.apikey = key ? key : "";
    cfg.cityId = cid;
    cfg.city = city ? city : "";
    cfg.lat = lat;
    cfg.lon = lon;
    cfg.profile = prof;
    cfg.updated = false;
    return true;
  };

  bool ok = false;
  if (profiles && idx >= 0 && idx < (int)profiles.size())
    ok = takeCfg(profiles[idx][T_cfg], idx);
  if (!ok && profiles) {
    for (size_t i = 0; i < profiles.size(); ++i) {
      if (takeCfg(profiles[i][T_cfg], (int)i)) { ok = true; break; }
    }
  }
  return ok;
}

void weatherPersistConfig(const WeatherConfig& cfg) {
  if (!cfg.city.length() && !cfg.hasCoords()) return;
  std::lock_guard<std::mutex> lock(weatherCfgMutex);
  JsonDocument doc;
  if (embuifs::deserializeFile(doc, "/weather.json")) return;
  JsonArray profiles = doc[T_profiles].as<JsonArray>();
  int idx = cfg.profile >= 0 ? cfg.profile : (doc[T_last_profile] | 0);
  if (!profiles || idx < 0 || idx >= (int)profiles.size()) return;
  JsonObject p = profiles[idx].as<JsonObject>();
  if (p.isNull()) {
    profiles[idx].to<JsonObject>();
    p = profiles[idx].as<JsonObject>();
  }
  JsonObject c = p[T_cfg].isNull() ? p[T_cfg].to<JsonObject>() : p[T_cfg].as<JsonObject>();
  if (cfg.city.length()) c["city"] = cfg.city;
  if (cfg.hasCoords()) {
    c["lat"] = cfg.lat;
    c["lon"] = cfg.lon;
  }
  embuifs::serialize2file(doc, "/weather.json");
}

// ---- OpenWeatherMap -------------------------------------------------------

static bool fetchOwm(WeatherData& d, WeatherConfig& cfg) {
  if (!cfg.hasOwm()) return false;

  String base = String("http://api.openweathermap.org/data/2.5/");
  String suffix = String("?units=metric&lang=ru&id=") + String((unsigned long)cfg.cityId) +
                  "&APPID=" + cfg.apikey;

  JsonDocument curFilter;
  {
    JsonObject f = curFilter.to<JsonObject>();
    f["name"] = true;
    f["weather"][0]["id"] = true;
    f["weather"][0]["description"] = true;
    f["main"]["temp"] = true;
    f["main"]["humidity"] = true;
    f["wind"]["speed"] = true;
    f["wind"]["deg"] = true;
    f["sys"]["sunrise"] = true;
    f["sys"]["sunset"] = true;
    f["coord"]["lat"] = true;
    f["coord"]["lon"] = true;
  }

  JsonDocument cur;
  if (!httpGetJson(base + "weather" + suffix, cur, &curFilter, 7000)) return false;
  JsonObject c = cur.as<JsonObject>();
  if (c["main"]["temp"].isNull()) return false;

  int curOwm = jint(c["weather"][0]["id"], 800);
  d.weatherCode = owmToWmo(curOwm);
  d.tempC = jnum(c["main"]["temp"]);
  d.tempMinC = d.tempC;
  d.tempMaxC = d.tempC;
  d.humidity = jint(c["main"]["humidity"]);
  d.windKmh = jnum(c["wind"]["speed"]) * 3.6f;
  d.windDeg = jint(c["wind"]["deg"]);
  copyStr(d.location, sizeof(d.location), c["name"] | "");
  copyStr(d.description, sizeof(d.description), c["weather"][0]["description"] | wmoDescRu(d.weatherCode));
  fmtLocalTime((time_t)(c["sys"]["sunrise"] | 0LL), d.sunrise);
  fmtLocalTime((time_t)(c["sys"]["sunset"] | 0LL), d.sunset);
  d.provider = 0;

  // Remember coordinates/name for fallback providers on the next failures.
  if (!cfg.hasCoords() && !c["coord"]["lat"].isNull() && !c["coord"]["lon"].isNull()) {
    cfg.lat = jnum(c["coord"]["lat"]);
    cfg.lon = jnum(c["coord"]["lon"]);
    cfg.updated = true;
  }
  if (cfg.city.isEmpty() && d.location[0]) {
    cfg.city = d.location;
    cfg.updated = true;
  }

  JsonDocument fcFilter;
  {
    JsonObject f = fcFilter.to<JsonObject>();
    f["list"][0]["dt"] = true;
    f["list"][0]["main"]["temp"] = true;
    f["list"][0]["main"]["temp_min"] = true;
    f["list"][0]["main"]["temp_max"] = true;
    f["list"][0]["weather"][0]["id"] = true;
    f["list"][0]["sys"]["pod"] = true;
    f["list"][0]["pop"] = true;
  }

  JsonDocument fc;
  if (httpGetJson(base + "forecast" + suffix, fc, &fcFilter, 7000)) {
    JsonArray list = fc["list"].as<JsonArray>();
    time_t nowT = time(nullptr);
    struct tm nowTm;
    localtime_r(&nowT, &nowTm);
    time_t hour0 = nowT - nowTm.tm_sec - nowTm.tm_min * 60;

    if (list.size()) {
      // Aggregate today's min/max and the next three days.
      float tminToday = d.tempMinC, tmaxToday = d.tempMaxC;
      bool todayAny = false;
      struct DayAcc {
        int key;
        int8_t wday;
        float tmin, tmax;
        int pop;
        int code;
        int middayDist;
      } acc[WEATHER_FORECAST_DAYS];
      int na = 0;

      for (JsonObject e : list) {
        time_t dt = (time_t)(e["dt"] | 0LL);
        if (!dt) continue;
        float t = jnum(e["main"]["temp"]);
        float tmin = e["main"]["temp_min"].isNull() ? t : jnum(e["main"]["temp_min"]);
        float tmax = e["main"]["temp_max"].isNull() ? t : jnum(e["main"]["temp_max"]);
        int pop = e["pop"].isNull() ? -1 : (int)lroundf(jnum(e["pop"]) * 100.0f);
        int code = owmToWmo(jint(e["weather"][0]["id"], 800));
        struct tm et;
        localtime_r(&dt, &et);
        bool sameDay = et.tm_year == nowTm.tm_year && et.tm_yday == nowTm.tm_yday;
        if (sameDay) {
          if (!todayAny) { tminToday = tmin; tmaxToday = tmax; todayAny = true; }
          else {
            tminToday = min(tminToday, tmin);
            tmaxToday = max(tmaxToday, tmax);
          }
          continue;
        }
        int key = et.tm_year * 400 + et.tm_yday;
        int j = -1;
        for (int k = 0; k < na; ++k)
          if (acc[k].key == key) { j = k; break; }
        int dist = abs(et.tm_hour - 12);
        if (j < 0) {
          if (na >= WEATHER_FORECAST_DAYS) continue;
          j = na++;
          acc[j].key = key;
          acc[j].wday = (int8_t)et.tm_wday;
          acc[j].tmin = tmin;
          acc[j].tmax = tmax;
          acc[j].pop = pop;
          acc[j].code = code;
          acc[j].middayDist = dist;
        } else {
          acc[j].tmin = min(acc[j].tmin, tmin);
          acc[j].tmax = max(acc[j].tmax, tmax);
          if (pop > acc[j].pop) acc[j].pop = pop;
          if (dist < acc[j].middayDist) {
            acc[j].middayDist = dist;
            acc[j].code = code;
          }
        }
      }
      if (todayAny) {
        d.tempMinC = tminToday;
        d.tempMaxC = tmaxToday;
      }
      for (int k = 0; k < na && k < WEATHER_FORECAST_DAYS; ++k) {
        d.days[k].wday = acc[k].wday;
        d.days[k].weatherCode = acc[k].code;
        d.days[k].tempMinC = acc[k].tmin;
        d.days[k].tempMaxC = acc[k].tmax;
        d.days[k].precipChance = acc[k].pop;
      }

      // Fill hourly slots for the next 12h (+12h slot) from 3-hour steps.
      bool anyHour = false;
      for (int i = 0; i < WEATHER_ICON_HOURS; ++i) {
        time_t target = hour0 + (time_t)i * 3600;
        long bestDiff = LONG_MAX;
        time_t prevDt = 0, nextDt = 0;
        float prevT = 0.0f, nextT = 0.0f, bestT = d.tempC;
        bool havePrev = false, haveNext = false;
        int bestCode = d.weatherCode, bestPop = -1;
        bool bestNight = false;
        for (JsonObject e : list) {
          time_t dt = (time_t)(e["dt"] | 0LL);
          if (!dt) continue;
          float t = jnum(e["main"]["temp"]);
          if (dt <= target && (!havePrev || dt > prevDt)) { prevDt = dt; prevT = t; havePrev = true; }
          if (dt >= target && (!haveNext || dt < nextDt)) { nextDt = dt; nextT = t; haveNext = true; }
          long long diff = (long long)dt - (long long)target;
          if (diff < 0) diff = -diff;
          if (diff < bestDiff) {
            bestDiff = (long)diff;
            bestT = t;
            bestCode = owmToWmo(jint(e["weather"][0]["id"], 800));
            bestPop = e["pop"].isNull() ? -1 : (int)lroundf(jnum(e["pop"]) * 100.0f);
            const char* pod = e["sys"]["pod"] | "";
            bestNight = pod && *pod == 'n';
          }
        }
        if (bestDiff == LONG_MAX) break;
        if (i < WEATHER_FORECAST_HOURS) {
          float tv = bestT;
          if (havePrev && haveNext && nextDt > prevDt) {
            tv = prevT + (nextT - prevT) * ((float)(target - prevDt) / (float)(nextDt - prevDt));
          } else if (havePrev && !haveNext) {
            tv = prevT;
          } else if (!havePrev && haveNext) {
            tv = nextT;
          }
          d.hourTempC[i] = tv;
          d.hourPrecip[i] = (int8_t)bestPop;
        }
        d.hourCode[i] = (int8_t)bestCode;
        d.hourDay[i] = bestNight ? 0 : 1;
        anyHour = true;
      }
      if (anyHour) d.hourStart = (int8_t)nowTm.tm_hour;
    }
  } else {
    LOGW(T_Main, println, "Weather forecast fetch failed, using current only");
  }
  return true;
}

// ---- Open-Meteo -----------------------------------------------------------

static bool fetchOpenMeteo(WeatherData& d, WeatherConfig& cfg) {
  if (!cfg.hasCoords()) {
    if (cfg.city.isEmpty()) return false;
    String gurl = String("http://geocoding-api.open-meteo.com/v1/search?count=1&language=ru&format=json&name=") +
                  urlEncode(cfg.city);
    JsonDocument gdoc;
    if (!httpGetJson(gurl, gdoc, nullptr, 7000)) return false;
    JsonObject r = gdoc["results"][0];
    if (r.isNull() || r["latitude"].isNull() || r["longitude"].isNull()) return false;
    cfg.lat = jnum(r["latitude"]);
    cfg.lon = jnum(r["longitude"]);
    cfg.updated = true;
  }

  String url = String("http://api.open-meteo.com/v1/forecast?latitude=") + String(cfg.lat, 4) +
               "&longitude=" + String(cfg.lon, 4) +
               "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m,wind_direction_10m,is_day"
               "&hourly=temperature_2m,precipitation_probability,weather_code,is_day"
               "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,sunrise,sunset"
               "&timezone=auto&forecast_days=4";

  JsonDocument filt;
  {
    JsonObject f = filt.to<JsonObject>();
    f["current"]["temperature_2m"] = true;
    f["current"]["relative_humidity_2m"] = true;
    f["current"]["weather_code"] = true;
    f["current"]["wind_speed_10m"] = true;
    f["current"]["wind_direction_10m"] = true;
    f["current"]["is_day"] = true;
    f["hourly"]["time"] = true;
    f["hourly"]["temperature_2m"] = true;
    f["hourly"]["precipitation_probability"] = true;
    f["hourly"]["weather_code"] = true;
    f["hourly"]["is_day"] = true;
    f["daily"]["time"] = true;
    f["daily"]["weather_code"] = true;
    f["daily"]["temperature_2m_max"] = true;
    f["daily"]["temperature_2m_min"] = true;
    f["daily"]["precipitation_probability_max"] = true;
    f["daily"]["sunrise"] = true;
    f["daily"]["sunset"] = true;
  }

  JsonDocument doc;
  if (!httpGetJson(url, doc, &filt, 8000)) return false;
  JsonObject cur = doc["current"];
  if (cur.isNull() || cur["temperature_2m"].isNull()) return false;

  d.provider = 2;
  d.weatherCode = jint(cur["weather_code"]);
  d.tempC = jnum(cur["temperature_2m"]);
  d.tempMinC = d.tempC;
  d.tempMaxC = d.tempC;
  d.humidity = jint(cur["relative_humidity_2m"]);
  d.windKmh = jnum(cur["wind_speed_10m"]);
  d.windDeg = jint(cur["wind_direction_10m"]);
  copyStr(d.location, sizeof(d.location), cfg.city.length() ? cfg.city.c_str() : "Погода");
  copyStr(d.description, sizeof(d.description), wmoDescRu(d.weatherCode));

  JsonArray dtime = doc["daily"]["time"].as<JsonArray>();
  JsonArray dcode = doc["daily"]["weather_code"].as<JsonArray>();
  JsonArray dtmax = doc["daily"]["temperature_2m_max"].as<JsonArray>();
  JsonArray dtmin = doc["daily"]["temperature_2m_min"].as<JsonArray>();
  JsonArray dprec = doc["daily"]["precipitation_probability_max"].as<JsonArray>();
  JsonArray drise = doc["daily"]["sunrise"].as<JsonArray>();
  JsonArray dset = doc["daily"]["sunset"].as<JsonArray>();

  if (drise && drise.size() > 0) hmFromIso(drise[0] | "", d.sunrise);
  if (dset && dset.size() > 0) hmFromIso(dset[0] | "", d.sunset);
  if (dtmax && dtmax.size() > 0 && !dtmax[0].isNull()) d.tempMaxC = jnum(dtmax[0]);
  if (dtmin && dtmin.size() > 0 && !dtmin[0].isNull()) d.tempMinC = jnum(dtmin[0]);

  for (int k = 0; k < WEATHER_FORECAST_DAYS; ++k) {
    int di = k + 1;
    if (!dtime || di >= (int)dtime.size()) break;
    struct tm day;
    if (parseYmd(dtime[di] | "", day)) d.days[k].wday = (int8_t)day.tm_wday;
    if (dcode && di < (int)dcode.size() && !dcode[di].isNull())
      d.days[k].weatherCode = jint(dcode[di]);
    if (dtmax && di < (int)dtmax.size() && !dtmax[di].isNull())
      d.days[k].tempMaxC = jnum(dtmax[di]);
    if (dtmin && di < (int)dtmin.size() && !dtmin[di].isNull())
      d.days[k].tempMinC = jnum(dtmin[di]);
    if (dprec && di < (int)dprec.size() && !dprec[di].isNull())
      d.days[k].precipChance = (int)lroundf(jnum(dprec[di]));
  }

  JsonArray htime = doc["hourly"]["time"].as<JsonArray>();
  JsonArray htemp = doc["hourly"]["temperature_2m"].as<JsonArray>();
  JsonArray hprec = doc["hourly"]["precipitation_probability"].as<JsonArray>();
  JsonArray hcode = doc["hourly"]["weather_code"].as<JsonArray>();
  JsonArray hday = doc["hourly"]["is_day"].as<JsonArray>();

  time_t nowT = time(nullptr);
  struct tm nowTm;
  localtime_r(&nowT, &nowTm);
  time_t hour0 = nowT - nowTm.tm_sec - nowTm.tm_min * 60;
  int start = -1;
  if (htime) {
    for (size_t i = 0; i < htime.size(); ++i) {
      time_t t = parseIsoLocal(htime[i] | "");
      if (t && t >= hour0) { start = (int)i; break; }
    }
  }
  if (start >= 0) {
    bool got = false;
    for (int i = 0; i < WEATHER_ICON_HOURS; ++i) {
      int j = start + i;
      if (j >= (int)htime.size()) break;
      if (i < WEATHER_FORECAST_HOURS) {
        if (htemp && j < (int)htemp.size() && !htemp[j].isNull())
          d.hourTempC[i] = jnum(htemp[j]);
        if (hprec && j < (int)hprec.size() && !hprec[j].isNull())
          d.hourPrecip[i] = (int8_t)(int)lroundf(jnum(hprec[j]));
        else
          d.hourPrecip[i] = -1;
      }
      if (hcode && j < (int)hcode.size() && !hcode[j].isNull())
        d.hourCode[i] = (int8_t)jint(hcode[j]);
      d.hourDay[i] = (hday && j < (int)hday.size()) ? (jint(hday[j]) ? 1 : 0) : 1;
      got = true;
    }
    if (got) d.hourStart = (int8_t)nowTm.tm_hour;
  }
  return true;
}

// ---- weather_service ------------------------------------------------------
// Static JSON service: https://github.com/kostya4000/weather_service
// The weather-data branch mirrors the built files for plain-HTTP clients.

#define WEATHER_SERVICE_BASE "http://rawcdn.githack.com/kostya4000/weather_service/"

// rawcdn.githack.com caches every URL path as immutable, so the service
// workflow publishes each half-hourly build to its own branch
// weather-data-YYYYMMDDHHMM (UTC). Current slot + two previous slots cover
// workflow delay; without valid time the provider is skipped.
static String weatherServiceBranch(int backSlots) {
  time_t now = time(nullptr);
  if (now < 1700000000) return String();
  now -= now % 1800;
  now -= (time_t)backSlots * 1800;
  struct tm t;
  gmtime_r(&now, &t);
  char b[40];
  snprintf(b, sizeof(b), "weather-data-%04d%02d%02d%02d%02d",
           t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
  return String(b);
}

static String weatherServiceUrl(const String& branch, const String& path) {
  return String(WEATHER_SERVICE_BASE) + branch + "/api/v1/" + path;
}

// Transliterate a Cyrillic city name to the stable Latin city id used by the
// service (same rules as scripts/prepare_cities.py: а->a, ж->zh, й->y, ...).
static String weatherCitySlug(const String& city) {
  static const char* const tr[32] = {
    "a", "b", "v", "g", "d", "e", "zh", "z", "i", "y", "k", "l", "m", "n",
    "o", "p", "r", "s", "t", "u", "f", "kh", "ts", "ch", "sh", "sch", "", "y",
    "", "e", "yu", "ya"
  };
  String out;
  out.reserve(city.length() + 8);
  const uint8_t* p = (const uint8_t*)city.c_str();
  size_t n = city.length();
  bool dash = false;
  for (size_t i = 0; i < n;) {
    uint8_t c = p[i];
    if (c < 0x80) {
      if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z')) {
        out += (char)c;
        dash = false;
      } else if (c >= 'A' && c <= 'Z') {
        out += (char)(c - 'A' + 'a');
        dash = false;
      } else if (c == ' ' || c == '-' || c == '_') {
        if (out.length() && !dash) { out += '-'; dash = true; }
      }
      ++i;
    } else if ((c == 0xD0 || c == 0xD1) && i + 1 < n) {
      uint8_t c2 = p[i + 1];
      uint32_t cp = 0;
      if (c == 0xD0 && c2 >= 0x90 && c2 <= 0xBF) cp = 0x0410 + (c2 - 0x90);
      else if (c == 0xD0 && c2 >= 0x80 && c2 <= 0x8F) cp = 0x0400 + (c2 - 0x80);
      else if (c == 0xD1 && c2 >= 0x80 && c2 <= 0x8F) cp = 0x0440 + (c2 - 0x80);
      else if (c == 0xD1 && c2 >= 0x90 && c2 <= 0x9F) cp = 0x0450 + (c2 - 0x90);
      if (cp >= 0x0410 && cp <= 0x042F) cp += 0x20;
      else if (cp == 0x0401) cp = 0x0451;
      if (cp == 0x0451) {
        out += 'e';
        dash = false;
      } else if (cp >= 0x0430 && cp <= 0x044F) {
        out += tr[cp - 0x0430];
        dash = false;
      }
      i += 2;
    } else {
      ++i;
    }
  }
  while (out.length() && out[out.length() - 1] == '-') out.remove(out.length() - 1);
  return out;
}

// Stream api/v1/nearest.json (JSON strings "lat,lon,id") and pick the city closest
// to cfg coordinates, so non-city locations (e.g. Исток) still resolve.
static bool weatherServiceNearestId(float lat, float lon, const String& branch, String& outId) {
  String url = weatherServiceUrl(branch, "nearest.json");
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(url)) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    LOGW(T_Main, printf, "Weather service index HTTP %d\n", code);
    http.end();
    return false;
  }
  String body = http.getString();
  http.end();
  char buf[96];
  size_t len = 0;
  float best = 1e9f;
  String bestId;
  auto takeLine = [&]() {
    if (!len) return;
    buf[len] = 0;
    float clat = 0.0f, clon = 0.0f;
    char cid[64];
    char* q1 = strchr(buf, '"');
    if (q1) {
      char* q2 = strchr(q1 + 1, '"');
      if (q2) *q2 = 0;
    }
    const char* rec = q1 ? q1 + 1 : buf;
    if (sscanf(rec, "%f,%f,%63[^\r\n]", &clat, &clon, cid) == 3) {
      float dlat = clat - lat;
      float dlon = (clon - lon) * cosf(lat * 0.0174532925f);
      float dist = sqrtf(dlat * dlat + dlon * dlon) * 111.32f;
      if (dist < best) {
        best = dist;
        bestId = cid;
      }
    }
    len = 0;
  };
  for (size_t i = 0; i < body.length(); ++i) {
    char c = body[i];
    if (c == '\n') takeLine();
    else if (len < sizeof(buf) - 1) buf[len++] = c;
  }
  takeLine();
  if (best > 120.0f || !bestId.length()) return false;
  outId = bestId;
  return true;
}

static bool fetchWeatherServiceById(WeatherData& d, WeatherConfig& cfg, const String& id,
                                    const String& branch) {
  String url = weatherServiceUrl(branch, "weather/" + id + ".json");
  JsonDocument filt;
  {
    JsonObject f = filt.to<JsonObject>();
    f["city"] = true;
    f["current"]["temperature"] = true;
    f["current"]["humidity"] = true;
    f["current"]["wind"] = true;
    f["current"]["weather_code"] = true;
    f["today"]["temperature_min"] = true;
    f["today"]["temperature_max"] = true;
    f["tomorrow"]["date"] = true;
    f["tomorrow"]["temperature_min"] = true;
    f["tomorrow"]["temperature_max"] = true;
    f["tomorrow"]["precipitation_probability"] = true;
    f["tomorrow"]["weather_code"] = true;
  }
  JsonDocument doc;
  if (!httpGetJson(url, doc, &filt, 8000)) return false;
  JsonObject cur = doc["current"];
  if (cur.isNull() || cur["temperature"].isNull()) return false;

  d.provider = 1;
  d.weatherCode = jint(cur["weather_code"], 3);
  d.tempC = jnum(cur["temperature"]);
  d.tempMinC = d.tempC;
  d.tempMaxC = d.tempC;
  d.humidity = jint(cur["humidity"]);
  d.windKmh = jnum(cur["wind"]) * 3.6f;
  d.windDeg = 0;

  const char* city = doc["city"] | "";
  copyStr(d.location, sizeof(d.location),
          city[0] ? city : (cfg.city.length() ? cfg.city.c_str() : "Погода"));
  copyStr(d.description, sizeof(d.description), wmoDescRu(d.weatherCode));

  JsonObject today = doc["today"];
  if (!today.isNull()) {
    if (!today["temperature_min"].isNull()) d.tempMinC = jnum(today["temperature_min"]);
    if (!today["temperature_max"].isNull()) d.tempMaxC = jnum(today["temperature_max"]);
  }
  JsonObject tmr = doc["tomorrow"];
  if (!tmr.isNull()) {
    struct tm day;
    if (parseYmd(tmr["date"] | "", day)) d.days[0].wday = (int8_t)day.tm_wday;
    d.days[0].weatherCode = jint(tmr["weather_code"], 3);
    if (!tmr["temperature_min"].isNull()) d.days[0].tempMinC = jnum(tmr["temperature_min"]);
    if (!tmr["temperature_max"].isNull()) d.days[0].tempMaxC = jnum(tmr["temperature_max"]);
    if (!tmr["precipitation_probability"].isNull())
      d.days[0].precipChance = (int)lroundf(jnum(tmr["precipitation_probability"]));
  }
  return true;
}

static bool fetchWeatherService(WeatherData& d, WeatherConfig& cfg) {
  String id = cfg.city.length() ? weatherCitySlug(cfg.city) : String();
  String nearId;
  // GitHub schedules can be delayed for hours; probe up to 12 half-hour slots
  // (6 h) and remember the nearest city once a branch resolves it.
  for (int back = 0; back < 12; ++back) {
    String branch = weatherServiceBranch(back);
    if (!branch.length()) return false;
    if (id.length() && fetchWeatherServiceById(d, cfg, id, branch)) return true;
    if (cfg.hasCoords()) {
      if (!nearId.length() && weatherServiceNearestId(cfg.lat, cfg.lon, branch, nearId)) {
        // resolved on this branch
      }
      if (nearId.length() && nearId != id &&
          fetchWeatherServiceById(d, cfg, nearId, branch))
        return true;
    }
  }
  return false;
}

bool weatherFetch(WeatherData& out, WeatherConfig& cfg) {
  initWeatherData(out);
  bool ok = false;
  if (cfg.hasOwm()) ok = fetchOwm(out, cfg);
  if (!ok) ok = fetchWeatherService(out, cfg);
  if (!ok && cfg.hasFallback()) ok = fetchOpenMeteo(out, cfg);
  if (!ok) return false;
  out.valid = true;
  time_t nowT = time(nullptr);
  finalizeWeather(out, nowT);
  LOGI(T_Main, printf, "Weather source: %s\n",
       out.provider == 0 ? "OpenWeatherMap" : (out.provider == 1 ? "weather_service" : "Open-Meteo"));
  return true;
}

static void loadApiConfig() {
  WeatherConfig c;
  _apiOk = weatherLoadConfig(c);
  _apiKey = c.apikey;
  _city = c.city;
  _cityId = c.cityId;
  _lat = c.lat;
  _lon = c.lon;
  _profile = c.profile;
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

static bool fetchWeather() {
  // Re-read /weather.json on every fetch: the weather service may have
  // auto-saved OpenWeatherMap coordinates/city while this module was already
  // active, and fallback providers need those even if _cfgLoaded was true.
  loadApiConfig();
  if (!_apiOk) return false;
  WeatherConfig cfg;
  cfg.apikey = _apiKey;
  cfg.cityId = _cityId;
  cfg.city = _city;
  cfg.lat = _lat;
  cfg.lon = _lon;
  cfg.profile = _profile;

  WeatherData fresh;
  bool ok = weatherFetch(fresh, cfg);
  if (cfg.updated) {
    _apiKey = cfg.apikey;
    _cityId = cfg.cityId;
    _city = cfg.city;
    _lat = cfg.lat;
    _lon = cfg.lon;
    _profile = cfg.profile;
    weatherPersistConfig(cfg);
  }
  if (!ok) return false;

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
  if (!_apiOk) loadApiConfig();   // pick up config saved while idle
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
