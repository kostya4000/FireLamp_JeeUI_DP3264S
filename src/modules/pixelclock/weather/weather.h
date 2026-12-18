/*
 * AnimatedPixelClock - Weather Module (OpenWeatherMap)
 *
 * Background FreeRTOS task fetches current conditions and the 5-day / 3-hour
 * forecast from openweathermap.org and publishes a small snapshot struct the
 * weather clock style reads. API key and city id are taken from the
 * FireLamp "weather service" module configuration (/modules.json -> weather).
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

// One day after today, for the forecast layout
struct WeatherDay {
  int8_t wday;           // 0 = Sunday; -1 when the day is missing
  int weatherCode;       // WMO-like code (converted from OpenWeatherMap id)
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
  int weatherCode;       // WMO-like code (converted from OpenWeatherMap id)
  char sunrise[6];       // "HH:MM"
  char sunset[6];        // "HH:MM"
  WeatherDay days[WEATHER_FORECAST_DAYS];  // tomorrow onwards
  int8_t hourStart;      // local hour of hourTempC[0]; -1 when hourly data is missing
  float hourTempC[WEATHER_FORECAST_HOURS];
  int8_t hourPrecip[WEATHER_FORECAST_HOURS];  // precipitation probability %, -1 if unknown
  unsigned long fetchedAt;  // millis() of the last successful fetch
};

// Call from loop(). When a fetch is due it starts a task for that one fetch,
// and the task deletes itself when done. Returns at once when weather is
// disabled or unconfigured, so it is safe to call unconditionally.
void weatherLoop();

// Thread-safe snapshot of the latest data.
WeatherData getWeather();

// True when the user has enabled weather and the API key + city id are set
// in the weather service module configuration.
bool weatherConfigured();

// Wake up the fetch loop on the next weatherLoop() (call after weather
// settings or API credentials change).
void weatherSettingsChanged();

// Mark the weather clock overlay as currently displayed (enables fetching).
void weatherClockSetActive(bool active);

// Map a WMO weather code to an icon kind.
WeatherIconKind weatherIconFromCode(int wmoCode);

#endif
