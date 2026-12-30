/*
 * AnimatedPixelClock - Weather Module
 *
 * Background FreeRTOS task fetches current conditions and forecast and
 * publishes a small snapshot struct the weather clock style reads.
 * Providers: OpenWeatherMap (if API key + city id are set), then
 * weather_service (static JSON by city name or nearest city by coordinates),
 * then Open-Meteo (by coordinates or city name). Configuration lives in the
 * FireLamp "weather service" module profile (/weather.json).
 */

#ifndef PIXELCLOCK_WEATHER_H
#define PIXELCLOCK_WEATHER_H

#include <Arduino.h>

// Condition groups the icon renderer understands (mapped from WMO codes).
enum WeatherIconKind : uint8_t {
  WICON_SUN = 0,
  WICON_PARTCLOUD,
  WICON_CLOUD,
  WICON_FOG,
  WICON_RAIN,
  WICON_SNOW,
  WICON_STORM,
};

#define WEATHER_FORECAST_DAYS 3
#define WEATHER_FORECAST_HOURS 12
#define WEATHER_ICON_HOURS (WEATHER_FORECAST_HOURS + 1)

// One day after today, for the forecast layout
struct WeatherDay {
  int8_t wday;           // 0 = Sunday; -1 when the day is missing
  int weatherCode;       // WMO weather code
  float tempMaxC;
  float tempMinC;
  int precipChance;      // max precipitation probability %, -1 if unknown
};

struct WeatherData {
  bool valid;            // true once at least one fetch succeeded
  float tempC;           // current temperature (Celsius)
  float tempMinC;        // today's minimum
  float tempMaxC;        // today's maximum
  int humidity;          // relative humidity %
  float windKmh;         // wind speed km/h
  int windDeg;           // wind direction, degrees
  int weatherCode;       // current WMO weather code
  char sunrise[6];       // "HH:MM"
  char sunset[6];        // "HH:MM"
  char location[40];     // place name (UTF-8), may be empty
  char description[48];  // current condition text (Russian)
  uint8_t provider;      // 0 = OpenWeatherMap, 1 = weather_service, 2 = Open-Meteo
  WeatherDay days[WEATHER_FORECAST_DAYS];  // tomorrow onwards
  int8_t hourStart;      // local hour of hourTempC[0]; -1 when hourly data is missing
  float hourTempC[WEATHER_FORECAST_HOURS];
  int8_t hourPrecip[WEATHER_FORECAST_HOURS];  // precipitation probability %, -1 if unknown
  // Hourly condition for the next 12h (plus +12h slot), used by the text
  // service forecast icon. Filled even when only current conditions exist.
  int8_t hourCode[WEATHER_ICON_HOURS];
  uint8_t hourDay[WEATHER_ICON_HOURS];
  unsigned long fetchedAt;  // millis() of the last successful fetch
};

// Location/credentials shared by the weather service and weather clock.
struct WeatherConfig {
  String apikey;
  uint32_t cityId{0};
  float lat{0.0f}, lon{0.0f};
  String city;
  int profile{-1};       // profile index in /weather.json, -1 = last_profile
  bool updated{false};   // fetch learned coordinates/city name from OWM

  bool hasOwm() const { return apikey.length() && cityId; }
  bool hasCoords() const { return lat != 0.0f || lon != 0.0f; }
  bool hasFallback() const { return hasCoords() || city.length(); }
  bool configured() const { return hasOwm() || hasFallback(); }
};

bool weatherLoadConfig(WeatherConfig& cfg);
void weatherPersistConfig(const WeatherConfig& cfg);
// Fetch weather through the provider chain:
// OpenWeatherMap -> weather_service -> Open-Meteo.
// `out` is fully initialized; returns true if any provider succeeded.
bool weatherFetch(WeatherData& out, WeatherConfig& cfg);

// Call from loop(). When a fetch is due it starts a task for that one fetch,
// and the task deletes itself when done. Returns at once when weather is
// disabled or unconfigured, so it is safe to call unconditionally.
void weatherLoop();

// Thread-safe snapshot of the latest data.
WeatherData getWeather();

// True when the user has enabled weather and usable weather credentials or
// fallback location fields are set in the weather service profile.
bool weatherConfigured();

// Wake up the fetch loop on the next weatherLoop() (call after weather
// settings or API credentials change).
void weatherSettingsChanged();

// Mark the weather clock overlay as currently displayed (enables fetching).
void weatherClockSetActive(bool active);

// Map a WMO weather code to an icon kind.
WeatherIconKind weatherIconFromCode(int wmoCode);

#endif
