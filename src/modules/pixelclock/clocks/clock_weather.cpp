/*
 * AnimatedPixelClock - Weather Clock (style 14)
 *
 * Time on top, animated condition icon + big temperature in the middle,
 * details row (min/max + humidity alternating with sunrise/sunset) at the
 * bottom. The optional forecast layout moves all of that into the left half
 * and lists the next three days on the right. Icon animation phases run off
 * millis() so there is no state to reset between style switches.
 */

#include "clocks.h"
#include "clock_globals.h"
#include "../display/display.h"
#include "../weather/weather.h"

// Layout
#define WTIME_Y 2
#define WICON_X 10
#define WICON_Y 24
#define WICON_SIZE 24
#define WDETAIL_Y 55
#define WDETAIL_SWAP_MS 5000

// Above this the rain and snow slant, clouds drift faster and streaks blow past
#define WWIND_KMH 30.0f

struct IconScene {
  int code;          // raw WMO code, for precipitation intensity
  bool night;
  bool windy;
  float t;           // seconds
  unsigned long ms;
};

static uint16_t scaleColor(uint16_t c, int num) {
  int r = ((c >> 11) & 31) * num / 255;
  int g = ((c >> 5) & 63) * num / 255;
  int b = (c & 31) * num / 255;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

// Halfway to white, for the cloud lit by a lightning flash
static uint16_t lightenColor(uint16_t c) {
  int r = (((c >> 11) & 31) + 31) / 2;
  int g = (((c >> 5) & 63) + 63) / 2;
  int b = ((c & 31) + 31) / 2;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

static uint32_t hash32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU;
  x ^= x >> 15; x *= 0x846ca68bU;
  x ^= x >> 16;
  return x;
}

static int parseHHMM(const char* s) {
  if (!s || strlen(s) < 5 || s[2] != ':') return -1;
  return ((s[0] - '0') * 10 + (s[1] - '0')) * 60 + (s[3] - '0') * 10 + (s[4] - '0');
}

static void drawCloudShape(int cx, int cy, uint16_t color) {
  // Puffy cloud built from three discs on a base bar, ~20px wide.
  pc_display.fillCircle(cx - 6, cy + 2, 4, color);
  pc_display.fillCircle(cx, cy - 1, 5, color);
  pc_display.fillCircle(cx + 6, cy + 2, 4, color);
  pc_display.fillRect(cx - 6, cy + 2, 13, 4, color);
}

// Disc that breathes by one pixel, with rays turning slowly around it.
// Alternate rays are shorter so the rotation reads.
static void drawSun(int cx, int cy, int r, float t, uint16_t color) {
  int disc = r + ((sinf(t * 1.6f) > 0.6f) ? 1 : 0);
  pc_display.fillCircle(cx, cy, disc, color);
  float spin = t * 0.5f;
  for (int i = 0; i < 8; i++) {
    float a = spin + i * (PI / 4.0f);
    int len = r + ((i % 2) ? 4 : 5);
    pc_display.drawLine(cx + (int)roundf(cosf(a) * (r + 2)), cy + (int)roundf(sinf(a) * (r + 2)),
                     cx + (int)roundf(cosf(a) * len), cy + (int)roundf(sinf(a) * len), color);
  }
}

static void drawMoon(int cx, int cy, int r, uint16_t color) {
  pc_display.fillCircle(cx, cy, r, color);
  pc_display.fillCircle(cx + r / 2 + 1, cy - r / 2, r - 1, DISPLAY_BLACK);
}

// Fixed star field around the moon, each star fading in and out on its own beat
static void drawStars(int x, int y, float t, int count) {
  static const int8_t STARS[][2] = {{2, 3}, {20, 1}, {24, 12}, {1, 18}, {22, 22}, {12, 0}};
  for (int i = 0; i < count && i < 6; i++) {
    float s = sinf(t * (0.9f + i * 0.23f) + i * 1.7f);
    if (s < -0.2f) continue;
    uint16_t c = scaleColor(DISPLAY_WHITE, s > 0.6f ? 255 : 110);
    int sx = x + STARS[i][0], sy = y + STARS[i][1];
    pc_display.drawPixel(sx, sy, c);
    if (s > 0.9f) {
      uint16_t d = scaleColor(DISPLAY_WHITE, 90);
      pc_display.drawPixel(sx - 1, sy, d);
      pc_display.drawPixel(sx + 1, sy, d);
      pc_display.drawPixel(sx, sy - 1, d);
      pc_display.drawPixel(sx, sy + 1, d);
    }
  }
}

// Precipitation strength from the WMO code: 0 light, 1 moderate, 2 heavy
static int precipLevel(int code) {
  switch (code) {
    case 51: case 56: case 61: case 66: case 71: case 77: case 80: case 85:
      return 0;
    case 55: case 57: case 65: case 67: case 75: case 82: case 86: case 99:
      return 2;
    default:
      return 1;
  }
}

static bool isDrizzle(int code) { return code >= 51 && code <= 57; }

static void drawRain(int cx, int top, int bottom, const IconScene& s, int level, uint16_t color) {
  static const int COUNT[] = {3, 5, 7};
  static const int STEP_MS[] = {60, 45, 32};
  int n = COUNT[level];
  int len = isDrizzle(s.code) ? 1 : (level == 2 ? 3 : 2);
  int fallH = bottom - top;
  uint16_t splash = scaleColor(color, 140);
  for (int i = 0; i < n; i++) {
    int x0 = cx - 8 + (n > 1 ? i * 16 / (n - 1) : 8);
    int fy = (int)((s.ms / STEP_MS[level] + (hash32(i + 7) % fallH)) % fallH);
    int slant = s.windy ? fy / 3 : 0;
    int x = x0 - slant;
    if (s.windy) pc_display.drawLine(x, top + fy, x + len / 2 + 1, top + fy - len + 1, color);
    else pc_display.drawFastVLine(x, top + fy, len, color);
    if (!isDrizzle(s.code) && fy >= fallH - 2) {
      pc_display.drawPixel(x - 1, bottom + 1, splash);
      pc_display.drawPixel(x + 1, bottom + 1, splash);
    }
  }
}

static void drawSnow(int cx, int top, int bottom, const IconScene& s, int level, uint16_t color) {
  static const int COUNT[] = {4, 6, 8};
  int n = COUNT[level];
  int fallH = bottom - top;
  for (int i = 0; i < n; i++) {
    int x0 = cx - 9 + (n > 1 ? i * 18 / (n - 1) : 9);
    int fy = (int)((s.ms / 110 + (hash32(i + 3) % fallH)) % fallH);
    int x = x0 + (int)roundf(1.5f * sinf(s.t * 2.0f + i * 1.3f)) - (s.windy ? fy / 2 : 0);
    int y = top + fy;
    if (i % 3 == 0) {
      pc_display.drawPixel(x, y, color);
      pc_display.drawPixel(x - 1, y, color);
      pc_display.drawPixel(x + 1, y, color);
      pc_display.drawPixel(x, y - 1, color);
      pc_display.drawPixel(x, y + 1, color);
    } else {
      pc_display.drawPixel(x, y, color);
    }
  }
}

// Short gust lines blowing right to left across the icon area
static void drawWindStreaks(int x, int y, const IconScene& s) {
  uint16_t c = scaleColor(DISPLAY_WHITE, 120);
  static const int ROWS[] = {2, 13, 22};
  for (int i = 0; i < 3; i++) {
    int span = 70;
    int pos = (int)((s.ms / 18 + i * 23) % span);
    int sx = x + 44 - pos;
    int len = 4 + i % 2 * 2;
    for (int k = 0; k < len; k++) {
      int px = sx + k;
      if (px >= 0 && px < x + 46) pc_display.drawPixel(px, y + ROWS[i], c);
    }
  }
}

// Lightning comes in random 500ms slots, about one in eight, as a double flash
static bool lightningOn(unsigned long ms, int* boltShift) {
  uint32_t slot = ms / 500;
  uint32_t h = hash32(slot * 2654435761U);
  if (h % 8 != 0) return false;
  unsigned long in = ms % 500;
  if (boltShift) *boltShift = (int)(h / 8 % 3) * 4 - 4;
  return in < 80 || (in >= 150 && in < 260);
}

static void drawWeatherIcon(int x, int y, WeatherIconKind kind, const IconScene& s) {
  uint16_t body = SPRITE_COLOR(COL_WEATHER_ICON);
  uint16_t accent = SPRITE_COLOR(COL_WEATHER_ACCENT);
  int cx = x + WICON_SIZE / 2;
  int cy = y + WICON_SIZE / 2;
  float drift = s.windy ? 1.1f : 0.5f;

  switch (kind) {
    case WICON_SUN: {
      if (s.night) {
        drawStars(x - 2, y - 2, s.t, 6);
        drawMoon(cx, cy, 7, body);
      } else {
        drawSun(cx, cy, 6, s.t, body);
      }
      break;
    }
    case WICON_PARTCLOUD: {
      if (s.night) {
        drawStars(x - 2, y - 2, s.t, 3);
        drawMoon(cx - 4, cy - 4, 5, body);
      } else {
        drawSun(cx - 4, cy - 4, 4, s.t, body);
      }
      int off = (int)roundf(3.0f * sinf(s.t * drift));
      drawCloudShape(cx + 3 + off, cy + 4, accent);
      break;
    }
    case WICON_CLOUD: {
      int back = (int)roundf(2.0f * sinf(s.t * drift * 0.7f));
      int front = (int)roundf(3.0f * sinf(s.t * drift + 1.0f));
      drawCloudShape(cx - 4 + back, cy - 5, scaleColor(body, 150));
      drawCloudShape(cx + 3 + front, cy + 2, body);
      break;
    }
    case WICON_FOG: {
      // Four haze lines swaying in alternating directions.
      for (int i = 0; i < 4; i++) {
        int yy = y + 5 + i * 5;
        int shift = (int)roundf(3.0f * sinf(s.t * drift * 1.6f + i * 0.9f));
        if (i % 2) shift = -shift;
        pc_display.drawFastHLine(x + 3 + shift, yy, 16, i % 2 ? accent : body);
      }
      break;
    }
    case WICON_RAIN: {
      drawRain(cx, cy + 1, y + WICON_SIZE + 2, s, precipLevel(s.code), accent);
      drawCloudShape(cx + (int)roundf(sinf(s.t * drift)), cy - 6, body);
      break;
    }
    case WICON_SNOW: {
      drawSnow(cx, cy + 1, y + WICON_SIZE + 2, s, precipLevel(s.code), accent);
      drawCloudShape(cx + (int)roundf(sinf(s.t * drift)), cy - 6, body);
      break;
    }
    case WICON_STORM: {
      int shift = 0;
      bool flash = lightningOn(s.ms, &shift);
      drawRain(cx, cy + 1, y + WICON_SIZE + 2, s, 1, accent);
      drawCloudShape(cx, cy - 6, flash ? lightenColor(body) : body);
      if (flash) {
        int bx = cx + shift;
        pc_display.drawLine(bx + 1, cy - 1, bx - 2, cy + 5, DISPLAY_WHITE);
        pc_display.drawLine(bx - 2, cy + 5, bx + 2, cy + 5, DISPLAY_WHITE);
        pc_display.drawLine(bx + 2, cy + 5, bx - 1, cy + 12, DISPLAY_WHITE);
      }
      break;
    }
  }

  if (s.windy) drawWindStreaks(x - 8, y - 4, s);
}

// Degree Celsius dot: small filled dot above the top-right of the last digit.
static void drawDegDot(int rightX, int y, int size, uint16_t color) {
  int d = (size >= 3) ? 3 : (size == 2 ? 2 : 1);
  // Place the dot to the right of the last digit's ink (not above its
  // columns), leaving a one-pixel gap so it does not merge with the number.
  int x = rightX - d + 1;
  int yy = y - d;
  if (yy < 0) yy = 0;
  pc_display.fillRect(x, yy, d, d, color);
}

// Big temperature: size-3 digits plus a degree dot above the last digit and unit letter.
static void drawTemperature(int x, int y, float tempC) {
  float t = settings.weatherUseFahrenheit ? tempC * 9.0f / 5.0f + 32.0f : tempC;
  char buf[8];
  snprintf(buf, sizeof(buf), "%d", (int)roundf(t));

  pc_display.setTextSize(3);
  pc_display.setTextColor(SPRITE_COLOR(COL_WEATHER_TEMP));
  pc_display.setCursor(x, y);
  pc_display.print(buf);

  int endX = x + strlen(buf) * 18;
  drawDegDot(endX, y, 3, SPRITE_COLOR(COL_WEATHER_TEMP));
  pc_display.setTextSize(1);
  pc_display.setCursor(endX + 2, y);
  pc_display.print(settings.weatherUseFahrenheit ? "F" : "C");
  pc_display.setTextColor(DISPLAY_WHITE);
}

static int toUnit(float tempC) {
  return (int)roundf(settings.weatherUseFahrenheit ? tempC * 9.0f / 5.0f + 32.0f : tempC);
}

static void printAt(int x, int y, const char* s, uint16_t color, int size = 1) {
  pc_display.setTextSize(size);
  pc_display.setTextColor(color);
  pc_display.setCursor(x, y);
  pc_display.print(s);
  pc_display.setTextColor(DISPLAY_WHITE);
}

static void printTempAt(int x, int y, const char* s, uint16_t color, int size = 1) {
  printAt(x, y, s, color, size);
  drawDegDot(x + (int)strlen(s) * 6 * size, y, size, color);
}

static void printTempRight(int rightX, int y, const char* s, uint16_t color, int size = 1) {
  int x = rightX - (int)strlen(s) * 6 * size;
  printTempAt(x, y, s, color, size);
}

static void printTempCentered(int x0, int w, int y, const char* s, uint16_t color, int size = 1) {
  int sw = (int)strlen(s) * 6 * size;
  int x = x0 + (w - sw) / 2;
  printTempAt(x, y, s, color, size);
}

// Localized single-line labels: the 5x8 built-in font has no Cyrillic, so
// Russian strings go through the U8G2 5x8 Cyrillic mask renderer instead.
static void printLabelAt(int x, int y, const char* en, const char* ru, uint16_t color) {
  if (clockLangRu()) drawLocalizedText(x, y, ru, color);
  else printAt(x, y, en, color);
}

static void printLabelCentered(int y, const char* en, const char* ru, uint16_t color) {
  if (clockLangRu()) {
    int w = localizedTextWidth(ru);
    int x = (SCREEN_WIDTH - w) / 2;
    drawLocalizedText(x < 0 ? 0 : x, y, ru, color);
  } else {
    int w = (int)strlen(en) * 6;
    int x = (SCREEN_WIDTH - w) / 2;
    printAt(x < 0 ? 0 : x, y, en, color);
  }
}

// 13x13 forecast icon with one-pixel motion. `phase` keeps neighbouring icons
// out of step with each other.
static void drawMiniIcon(int x, int y, int code, int phase) {
  uint16_t body = SPRITE_COLOR(COL_WEATHER_ICON);
  uint16_t accent = SPRITE_COLOR(COL_WEATHER_ACCENT);
  int cx = x + 6, cy = y + 6;
  unsigned long ms = millis() + phase * 1777UL;
  float t = ms / 1000.0f;
  int drift = (int)roundf(sinf(t * 0.7f));
  auto cloud = [](int ox, int oy, uint16_t c) {
    pc_display.fillCircle(ox - 3, oy + 1, 2, c);
    pc_display.fillCircle(ox + 1, oy - 1, 3, c);
    pc_display.fillCircle(ox + 4, oy + 1, 2, c);
    pc_display.fillRect(ox - 3, oy + 1, 8, 3, c);
  };
  auto drops = [&](int count, int stepMs, bool flakes) {
    for (int i = 0; i < count; i++) {
      int fy = (int)((ms / stepMs + i * 2) % 4);
      int dx = cx - 3 + i * 6 / max(1, count - 1);
      if (flakes) pc_display.drawPixel(dx + ((ms / 400 + i) % 2), cy + 3 + fy, accent);
      else pc_display.drawFastVLine(dx, cy + 3 + fy, 2, accent);
    }
  };
  switch (weatherIconFromCode(code)) {
    case WICON_SUN: {
      pc_display.fillCircle(cx, cy, 3, body);
      float spin = t * 0.6f;
      for (int i = 0; i < 8; i++) {
        float a = spin + i * PI / 4;
        pc_display.drawPixel(cx + (int)roundf(cosf(a) * 5), cy + (int)roundf(sinf(a) * 5), body);
      }
      break;
    }
    case WICON_PARTCLOUD:
      pc_display.fillCircle(cx - 2, cy - 2, 3, body);
      cloud(cx + 1 + drift, cy + 2, accent);
      break;
    case WICON_CLOUD:
      cloud(cx + drift, cy, body);
      break;
    case WICON_FOG:
      for (int i = 0; i < 3; i++) {
        int shift = (int)roundf(sinf(t * 1.1f + i * 1.2f));
        pc_display.drawFastHLine(x + 1 + shift, y + 3 + i * 3, 10, i % 2 ? accent : body);
      }
      break;
    case WICON_RAIN:
      drops(3, 90, false);
      cloud(cx, cy - 2, body);
      break;
    case WICON_SNOW:
      drops(3, 220, true);
      cloud(cx, cy - 2, body);
      break;
    case WICON_STORM: {
      drops(2, 90, false);
      bool flash = lightningOn(ms, nullptr);
      cloud(cx, cy - 2, flash ? lightenColor(body) : body);
      if (flash) {
        pc_display.drawLine(cx, cy + 2, cx - 2, cy + 5, DISPLAY_WHITE);
        pc_display.drawLine(cx - 2, cy + 5, cx + 1, cy + 7, DISPLAY_WHITE);
      }
      break;
    }
  }
}

static const char* const DAY_NAMES_EN[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char* const DAY_NAMES_RU[] = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};

static const char* dayName(int wday) {
  if (wday < 0 || wday > 6) return "";
  return clockLangRu() ? DAY_NAMES_RU[wday] : DAY_NAMES_EN[wday];
}

static int dayNameWidth(int wday) {
  const char* s = dayName(wday);
  return clockLangRu() ? localizedTextWidth(s) : (int)strlen(s) * 6;
}

static void drawDayName(int x, int y, int wday, uint16_t color) {
  if (wday < 0 || wday > 6) return;
  if (clockLangRu()) drawLocalizedText(x, y, DAY_NAMES_RU[wday], color);
  else printAt(x, y, DAY_NAMES_EN[wday], color);
}

struct ForecastInk {
  uint16_t temp, accent, dim, line;
};

static void precipText(char* buf, size_t len, int chance, bool percentSign) {
  if (chance < 0) snprintf(buf, len, "--");
  else if (percentSign) snprintf(buf, len, "%d%%", chance);
  else snprintf(buf, len, "%d", chance);
}

// Current weather squeezed into the left half of the panel
static void drawForecastLeft(const WeatherData& wx, const IconScene& scene, bool haveTime,
                             const struct tm& timeinfo, const ForecastInk& ink) {
  char buf[16];
  if (haveTime) {
    int displayHour, displayMin;
    bool isPM;
    formatTimeForDisplay(timeinfo.tm_hour, timeinfo.tm_min, displayHour, displayMin, isPM);
    snprintf(buf, sizeof(buf), "%02d%c%02d", displayHour, shouldShowColon() ? ':' : ' ', displayMin);
    printAt(2, 2, buf, digitColor(), 2);  // no AM/PM: the left half has no room for it
  } else {
    printLabelAt(2, 6, !ntpSynced ? "Syncing.." : "Time Error",
                 !ntpSynced ? "Синхр.." : "Сбой NTP", DISPLAY_WHITE);
  }

  drawWeatherIcon(2, 22, weatherIconFromCode(wx.weatherCode), scene);
  snprintf(buf, sizeof(buf), "%d", toUnit(wx.tempC));
  int len = (int)strlen(buf);
  int tw = len * 12;
  int tx = (tw <= 24) ? 30 : 26;
  printTempAt(tx, 26, buf, ink.temp, 2);

  char hiBuf[8], loBuf[8];
  snprintf(hiBuf, sizeof(hiBuf), "%d", toUnit(wx.tempMaxC));
  snprintf(loBuf, sizeof(loBuf), "%d", toUnit(wx.tempMinC));
  snprintf(buf, sizeof(buf), "%s\x18 %s\x19", hiBuf, loBuf);
  int sx = 4;
  printAt(sx, 55, buf, SPRITE_COLOR(COL_WEATHER_DETAIL));
  drawDegDot(sx + (int)strlen(hiBuf) * 6, 55, 1, SPRITE_COLOR(COL_WEATHER_DETAIL));
  drawDegDot(sx + ((int)strlen(hiBuf) + 2 + (int)strlen(loBuf)) * 6, 55, 1,
             SPRITE_COLOR(COL_WEATHER_DETAIL));
  pc_display.drawFastVLine(63, 2, 60, ink.line);
}

// One row per day: name over rain chance, icon, high over low
static void drawForecastRows(const WeatherData& wx, const ForecastInk& ink) {
  char buf[16];
  for (int i = 0; i < WEATHER_FORECAST_DAYS; i++) {
    const WeatherDay& d = wx.days[i];
    int y = 2 + i * 21;
    if (i < WEATHER_FORECAST_DAYS - 1) pc_display.drawFastHLine(66, y + 19, 60, ink.line);
    if (d.wday < 0 || d.wday > 6) continue;
    drawDayName(67, y + 1, d.wday, ink.dim);
    precipText(buf, sizeof(buf), d.precipChance, true);
    printAt(67, y + 10, buf, ink.accent);
    drawMiniIcon(92, y + 2, d.weatherCode, i);
    snprintf(buf, sizeof(buf), "%d", toUnit(d.tempMaxC));
    printTempRight(127, y + 1, buf, ink.temp);
    snprintf(buf, sizeof(buf), "%d", toUnit(d.tempMinC));
    printTempRight(127, y + 10, buf, ink.dim);
  }
}

// One column per day: name, icon, high, low, rain chance
static void drawForecastColumns(const WeatherData& wx, const ForecastInk& ink) {
  char buf[16];
  for (int i = 0; i < WEATHER_FORECAST_DAYS; i++) {
    const WeatherDay& d = wx.days[i];
    if (d.wday < 0 || d.wday > 6) continue;
    int x = 65 + i * 21;
    auto centred = [&](int y, const char* s, uint16_t c) {
      printAt(x + (21 - (int)strlen(s) * 6) / 2, y, s, c);
    };
    drawDayName(x + (21 - dayNameWidth(d.wday)) / 2, 2, d.wday, ink.dim);
    drawMiniIcon(x + 4, 13, d.weatherCode, i);
    snprintf(buf, sizeof(buf), "%d", toUnit(d.tempMaxC));
    printTempCentered(x, 21, 30, buf, ink.temp);
    snprintf(buf, sizeof(buf), "%d", toUnit(d.tempMinC));
    printTempCentered(x, 21, 40, buf, ink.dim);
    precipText(buf, sizeof(buf), d.precipChance, d.precipChance < 100);
    centred(54, buf, ink.accent);
  }
}

// Temperature curve over rain chance bars for the coming hours
static void drawForecastHours(const WeatherData& wx, const ForecastInk& ink) {
  const int gx = 66, gy = 12, gh = 36, n = WEATHER_FORECAST_HOURS;
  printLabelAt(66, 1, "NEXT 12H", "12 ЧАСОВ", ink.dim);
  float tmin = wx.hourTempC[0], tmax = wx.hourTempC[0];
  for (int i = 1; i < n; i++) {
    tmin = min(tmin, wx.hourTempC[i]);
    tmax = max(tmax, wx.hourTempC[i]);
  }
  if (tmax - tmin < 4.0f) {
    float mid = (tmax + tmin) / 2;
    tmin = mid - 2.0f;
    tmax = mid + 2.0f;
  }
  uint16_t bar = scaleColor(ink.accent, 120);
  for (int i = 0; i < n; i++) {
    int bh = max(0, (int)wx.hourPrecip[i]) * gh / 100;
    if (bh) pc_display.fillRect(gx + i * 5, gy + gh - bh, 4, bh, bar);
  }
  uint16_t curve = SPRITE_COLOR(COL_WEATHER_ICON);
  int px = 0, py = 0;
  for (int i = 0; i < n; i++) {
    int x = gx + i * 5 + 2;
    int y = gy + gh - 3 - (int)roundf((wx.hourTempC[i] - tmin) * (gh - 4) / (tmax - tmin));
    if (i) pc_display.drawLine(px, py, x, y, curve);
    px = x;
    py = y;
  }
  pc_display.drawFastHLine(gx, gy + gh, n * 5, ink.line);
  char buf[4];
  const int marks[] = {0, 5, n - 1};
  const int markX[] = {gx, gx + 25, gx + 48};
  for (int k = 0; k < 3; k++) {
    int h = (wx.hourStart + marks[k]) % 24;
    if (!settings.use24Hour) h = h % 12 == 0 ? 12 : h % 12;
    snprintf(buf, sizeof(buf), "%d", h);
    printAt(markX[k], 54, buf, ink.dim);
  }
}

// Tomorrow with the full animated icon, then the two days after as lines
static void drawForecastTomorrow(const WeatherData& wx, const ForecastInk& ink) {
  char buf[16];
  const WeatherDay& d = wx.days[0];
  printLabelAt(66, 1, "TOMORROW", "ЗАВТРА", ink.dim);
  IconScene s;
  s.code = d.weatherCode;
  s.night = false;
  s.windy = false;
  s.ms = millis();
  s.t = s.ms / 1000.0f;
  drawWeatherIcon(65, 11, weatherIconFromCode(d.weatherCode), s);

  snprintf(buf, sizeof(buf), "%d", toUnit(d.tempMaxC));
  int tw = strlen(buf) * 12;
  int tx = (tw <= 24) ? 94 : (127 - tw);
  printTempAt(tx, 14, buf, ink.temp, 2);
  char lo[8], pop[8];
  snprintf(lo, sizeof(lo), "%d", toUnit(d.tempMinC));
  precipText(pop, sizeof(pop), d.precipChance, true);
  if (94 + (int)strlen(lo) * 6 + 3 > 127 - (int)strlen(pop) * 6)
    precipText(pop, sizeof(pop), d.precipChance, false);
  printTempAt(94, 32, lo, ink.dim);
  printAt(127 - strlen(pop) * 6, 32, pop, ink.accent);

  pc_display.drawFastHLine(66, 43, 60, ink.line);
  for (int i = 1; i < WEATHER_FORECAST_DAYS; i++) {
    const WeatherDay& n = wx.days[i];
    if (n.wday < 0 || n.wday > 6) continue;
    int y = 46 + (i - 1) * 10;
    drawDayName(66, y, n.wday, ink.dim);
    char hbuf[8], lbuf[8];
    snprintf(hbuf, sizeof(hbuf), "%d", toUnit(n.tempMaxC));
    snprintf(lbuf, sizeof(lbuf), "%d", toUnit(n.tempMinC));
    snprintf(buf, sizeof(buf), "%s/%s", hbuf, lbuf);
    int x = 127 - (int)strlen(buf) * 6;
    printAt(x, y, buf, ink.temp);
    drawDegDot(x + (int)strlen(hbuf) * 6, y, 1, ink.temp);
    drawDegDot(127, y, 1, ink.temp);
  }
}

// Layouts 1-4: current weather on the left, a forecast on the right
static void drawForecastLayout(const WeatherData& wx, const IconScene& scene,
                               bool haveTime, const struct tm& timeinfo) {
  ForecastInk ink;
  ink.temp = SPRITE_COLOR(COL_WEATHER_TEMP);
  ink.accent = SPRITE_COLOR(COL_WEATHER_ACCENT);
  ink.dim = scaleColor(DISPLAY_WHITE, 150);
  ink.line = scaleColor(DISPLAY_WHITE, 60);

  drawForecastLeft(wx, scene, haveTime, timeinfo, ink);
  switch (settings.weatherLayout) {
    case 2: drawForecastColumns(wx, ink); break;
    case 3:
      if (wx.hourStart >= 0) drawForecastHours(wx, ink);
      else drawForecastRows(wx, ink);
      break;
    case 4: drawForecastTomorrow(wx, ink); break;
    default: drawForecastRows(wx, ink); break;
  }

  if (!wifiConnected) drawNoWiFiIcon(0, 0);
}

void displayClockWithWeather() {
  struct tm timeinfo;
  bool haveTime = getTimeWithTimeout(&timeinfo);
  WeatherData wx = getWeather();
  bool ready = settings.weatherEnabled && weatherConfigured() && wx.valid;

  IconScene scene;
  scene.code = wx.weatherCode;
  scene.ms = millis();
  scene.t = scene.ms / 1000.0f;
  scene.windy = wx.windKmh >= WWIND_KMH;
  scene.night = false;
  int rise = parseHHMM(wx.sunrise), set = parseHHMM(wx.sunset);
  if (haveTime && rise >= 0 && set > rise) {
    int nowMin = timeinfo.tm_hour * 60 + timeinfo.tm_min;
    scene.night = nowMin < rise || nowMin >= set;
  }

  if (ready && settings.weatherLayout >= 1) {
    drawForecastLayout(wx, scene, haveTime, timeinfo);
    return;
  }

  // --- Time row (size 2, centered) ---
  if (haveTime) {
    int displayHour, displayMin;
    bool isPM;
    formatTimeForDisplay(timeinfo.tm_hour, timeinfo.tm_min, displayHour,
                         displayMin, isPM);
    char timeStr[9];
    char separator = shouldShowColon() ? ':' : ' ';
    sprintf(timeStr, "%02d%c%02d", displayHour, separator, displayMin);

    pc_display.setTextSize(2);
    pc_display.setCursor((SCREEN_WIDTH - 5 * 12) / 2, WTIME_Y);
    pc_display.setTextColor(digitColor());
    pc_display.print(timeStr);
    pc_display.setTextColor(DISPLAY_WHITE);
    drawMeridiemIndicator(112, WTIME_Y + 4, isPM);
  } else {
    printLabelCentered(WTIME_Y + 4, !ntpSynced ? "Syncing time..." : "Time Error",
                       !ntpSynced ? "Синхр. времени..." : "Ошибка времени", DISPLAY_WHITE);
  }

  // --- Weather block ---
  pc_display.setTextSize(1);

  if (!settings.weatherEnabled || !weatherConfigured()) {
    printLabelCentered(34, "Weather not set up", "Погода не настроена", DISPLAY_WHITE);
    printLabelCentered(46, "Enable in web UI", "Настройте в веб-меню", DISPLAY_WHITE);
    return;
  }
  if (!wx.valid) {
    printLabelCentered(38, "Fetching weather...", "Загрузка погоды...", DISPLAY_WHITE);
    return;
  }

  drawWeatherIcon(WICON_X, WICON_Y, weatherIconFromCode(wx.weatherCode), scene);
  drawTemperature(52, WICON_Y + 3, wx.tempC);

  // --- Details row: min/max + humidity alternating with sun times ---
  char line[40];
  uint16_t detailColor = SPRITE_COLOR(COL_WEATHER_DETAIL);
  pc_display.setTextColor(detailColor);
  if ((millis() / WDETAIL_SWAP_MS) % 2 == 0) {
    float lo = wx.tempMinC, hi = wx.tempMaxC;
    if (settings.weatherUseFahrenheit) {
      lo = lo * 9.0f / 5.0f + 32.0f;
      hi = hi * 9.0f / 5.0f + 32.0f;
    }
    char hbuf[8], lbuf[8];
    snprintf(hbuf, sizeof(hbuf), "%d", (int)roundf(hi));
    snprintf(lbuf, sizeof(lbuf), "%d", (int)roundf(lo));
    snprintf(line, sizeof(line), "%s\x18 %s\x19 %d%%", hbuf, lbuf, wx.humidity);
    int w1 = (int)strlen(line) * 6;
    if (clockLangRu()) {
      const char* suffix = " влажн.";
      int w2 = localizedTextWidth(suffix);
      int x = (SCREEN_WIDTH - w1 - w2) / 2;
      if (x < 0) x = 0;
      pc_display.setCursor(x, WDETAIL_Y);
      pc_display.print(line);
      drawDegDot(x + (int)strlen(hbuf) * 6, WDETAIL_Y, 1, detailColor);
      drawDegDot(x + ((int)strlen(hbuf) + 2 + (int)strlen(lbuf)) * 6, WDETAIL_Y, 1, detailColor);
      drawLocalizedText(x + w1, WDETAIL_Y, suffix, detailColor);
    } else {
      snprintf(line, sizeof(line), "%s\x18 %s\x19  %d%% RH", hbuf, lbuf, wx.humidity);
      w1 = (int)strlen(line) * 6;
      int x = (SCREEN_WIDTH - w1) / 2;
      pc_display.setCursor(x, WDETAIL_Y);
      pc_display.print(line);
      drawDegDot(x + (int)strlen(hbuf) * 6, WDETAIL_Y, 1, detailColor);
      drawDegDot(x + ((int)strlen(hbuf) + 2 + (int)strlen(lbuf)) * 6, WDETAIL_Y, 1, detailColor);
    }
  } else {
    snprintf(line, sizeof(line), "\x18%s  \x19%s", wx.sunrise, wx.sunset);
    int w = strlen(line) * 6;
    pc_display.setCursor((SCREEN_WIDTH - w) / 2, WDETAIL_Y);
    pc_display.print(line);
  }
  pc_display.setTextColor(DISPLAY_WHITE);

  if (!wifiConnected) {
    drawNoWiFiIcon(0, 0);
  }
}
