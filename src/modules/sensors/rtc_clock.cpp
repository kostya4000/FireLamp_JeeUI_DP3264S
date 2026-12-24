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

#include "rtc_clock.hpp"
#include "components.hpp"
#include "timeProcessor.h"
#include <chrono>
#include "log.h"

static constexpr uint8_t BM8563_ADDR = 0x51;
static constexpr uint8_t DS32_ADDR   = 0x68;
static constexpr const char* T_bus = "bus";

// convert a struct tm (expressed in UTC) to time_t type - https://stackoverflow.com/a/75714048
static std::time_t timegm(std::tm const& t){
  using namespace std::chrono;
  return system_clock::to_time_t(
      sys_days{year{t.tm_year+1900} / (t.tm_mon+1) / t.tm_mday} +
      hours{t.tm_hour} + minutes{t.tm_min} + seconds{t.tm_sec});
}

static int bcd2int(uint8_t v){
  uint8_t hi = v >> 4, lo = v & 0x0F;
  if (hi > 9 || lo > 9) return -1;
  return hi * 10 + lo;
}

static uint8_t int2bcd(int v){
  if (v < 0) v = 0;
  return (uint8_t)(((v / 10) << 4) | (v % 10));
}

static bool i2c_read_regs(TwoWire* w, uint8_t addr, uint8_t reg, uint8_t* buf, size_t n){
  if (!w) return false;
  w->beginTransmission(addr);
  w->write(reg);
  if (w->endTransmission(true) != 0) return false;
  size_t got = w->requestFrom(addr, (uint8_t)n);
  if (got != n) return false;
  for (size_t i = 0; i < n; ++i)
    buf[i] = w->available() ? (uint8_t)w->read() : 0;
  return true;
}

static bool i2c_write_regs(TwoWire* w, uint8_t addr, uint8_t reg, const uint8_t* buf, size_t n){
  if (!w) return false;
  w->beginTransmission(addr);
  w->write(reg);
  w->write(buf, n);
  return w->endTransmission(true) == 0;
}

RTC_Clock::RTC_Clock(int32_t id) : GenericSensor(id){
  poll_rate = 3600;
  TimeProcessor::getInstance().attach_callback([this](){ _set_rtc_to_utc(); });
}

RTC_Clock::~RTC_Clock(){
  TimeProcessor::getInstance().attach_callback(nullptr);
}

void RTC_Clock::load_cfg(JsonVariantConst cfg){
  _chip = static_cast<rtc_chip_t>( cfg[T_model].as<uint32_t>() );
  bus = cfg[T_bus] | 0;
  if (bus > 1) bus = 0;
}

bool RTC_Clock::init(){
  online = false;
  _rtc.reset();
  TwoWire* w = gpio_ctl.i2c_bus(bus);
  if (!w){
    LOGW(T_clock, printf, "RTC: i2c%u is not configured\n", (unsigned)bus);
    return false;
  }

  switch (_chip){
    case rtc_chip_t::bm8563 :
      _rtc = std::make_unique<RTC_8563>(w);
      break;
    case rtc_chip_t::ds32xx :
      _rtc = std::make_unique<RTC_DS32>(w, DS32_ADDR);
      break;
    case rtc_chip_t::ds1307 :
      _rtc = std::make_unique<RTC_DS32>(w, DS32_ADDR);
      break;
    default:
      return false;
  }

  if (!_rtc || !_rtc->init()){
    _rtc.reset();
    LOGW(T_clock, printf, "RTC init failed on i2c%u\n", (unsigned)bus);
    return false;
  }
  // Validate that the bus transaction and BCD time registers are sane.
  tm probe;
  if (!_rtc->get_tm(&probe)){
    _rtc.reset();
    LOGW(T_clock, printf, "RTC read failed on i2c%u\n", (unsigned)bus);
    return false;
  }

  online = true;
  _init_from_utc_rtc();
  return online;
}

bool RTC_Clock::poll(){
  if (!_rtc) return false;
  tm rtc_tm;
  return _rtc->get_tm(&rtc_tm);
}

void RTC_Clock::_init_from_utc_rtc(){
  if (!_rtc) return;
  char buff[std::size("yyyy-mm-ddThh:mm:ss")];
  std::time_t t = std::time({});
  std::strftime(std::data(buff), std::size(buff), "%FT%T", std::localtime(&t));
  LOGD(T_clock, printf, "Sys clock:%s\n", buff);
  tm rtc_tm;
  if (!_rtc->get_tm(&rtc_tm)) return;
  // we keep RTC clock in UTC, as it is not capable to keep timezone rules and DST changes
  std::strftime(std::data(buff), std::size(buff), "%FT%T", &rtc_tm);
  LOGD(T_clock, printf, "RTC UTC clock:%s\n", buff);
    // if sys time >5 sec behind RTC time - reset system time to RTC's
  if ( difftime(timegm(rtc_tm), t) > 5){
    // convert RTC's UTC to localtime
    std::time_t rtc_time{timegm(rtc_tm)};
    timeval tv{rtc_time, 0};
    settimeofday(&tv, NULL);

    std::strftime(std::data(buff), std::size(buff), "%FT%T", std::localtime(&rtc_time));
    LOGI(T_clock, printf, "Sync local clock to RTC:%s\n", buff);
  }
}

void RTC_Clock::_set_rtc_to_utc(){
  if (!_rtc || !online) return;

  std::time_t t{std::time({})};
  // update RTC to UTC time
  if (!_rtc->set(std::gmtime(&t))){
    LOGW(T_clock, println, "RTC set failed");
    return;
  }

  char buff[std::size("yyyy-mm-ddThh:mm:ss")];
  std::strftime(std::data(buff), std::size(buff), "%FT%T",   std::gmtime(&t));
  LOGI(T_clock, printf, "Update RTC to UTC:%s\n", buff);
}

// ======= BM8563
bool RTC_8563::init(){
  if (!_w) return false;
  uint8_t sec = 0;
  return i2c_read_regs(_w, BM8563_ADDR, 0x02, &sec, 1);
}

bool RTC_8563::get_tm(tm* time){
  uint8_t b[7];
  // 0x02..0x08: seconds, minutes, hours, days, weekdays, months/century, years
  if (!i2c_read_regs(_w, BM8563_ADDR, 0x02, b, sizeof(b))) return false;
  int sec = bcd2int(b[0] & 0x7F);
  int min = bcd2int(b[1] & 0x7F);
  int hour = bcd2int(b[2] & 0x3F);
  int mday = bcd2int(b[3] & 0x3F);
  int wday = bcd2int(b[4] & 0x07);
  int mon = bcd2int(b[5] & 0x1F);
  int year = bcd2int(b[6]);
  if (sec < 0 || min < 0 || hour < 0 || mday < 1 || mday > 31 ||
      mon < 1 || mon > 12 || year < 0 || wday < 0) return false;
  time->tm_sec = sec;
  time->tm_min = min;
  time->tm_hour = hour;
  time->tm_mday = mday;
  time->tm_wday = wday;
  time->tm_mon = mon - 1;
  time->tm_year = year + ((b[5] & 0x80) ? 0 : 100);   // 20xx unless century bit set
  time->tm_isdst = -1;
  return true;
}

bool RTC_8563::set(tm* time){
  uint8_t b[7];
  b[0] = int2bcd(time->tm_sec);
  b[1] = int2bcd(time->tm_min);
  b[2] = int2bcd(time->tm_hour);
  b[3] = int2bcd(time->tm_mday);
  b[4] = int2bcd(time->tm_wday);
  b[5] = int2bcd(time->tm_mon + 1) | ((time->tm_year < 100) ? 0x80 : 0x00);
  b[6] = int2bcd(time->tm_year % 100);
  return i2c_write_regs(_w, BM8563_ADDR, 0x02, b, sizeof(b));
}

// ======= DS3231 / DS1307
bool RTC_DS32::init(){
  if (!_w) return false;
  uint8_t sec = 0;
  return i2c_read_regs(_w, _addr, 0x00, &sec, 1);
}

bool RTC_DS32::get_tm(tm* time){
  uint8_t b[7];
  // 0x00..0x06: seconds, minutes, hours, weekday, date, month, year
  if (!i2c_read_regs(_w, _addr, 0x00, b, sizeof(b))) return false;
  int sec = bcd2int(b[0] & 0x7F);
  int min = bcd2int(b[1] & 0x7F);
  int hour;
  if (b[2] & 0x40){
    // 12-hour mode
    int h = bcd2int(b[2] & 0x1F);
    bool pm = b[2] & 0x20;
    if (h < 1 || h > 12) return false;
    hour = (h % 12) + (pm ? 12 : 0);
  } else {
    hour = bcd2int(b[2] & 0x3F);
  }
  int wday = (b[3] & 0x07) - 1;
  int mday = bcd2int(b[4] & 0x3F);
  int mon = bcd2int(b[5] & 0x1F);
  int year = bcd2int(b[6]);
  if (sec < 0 || min < 0 || hour < 0 || hour > 23 || mday < 1 || mday > 31 ||
      mon < 1 || mon > 12 || year < 0) return false;
  if (wday < 0) wday = 0;
  time->tm_sec = sec;
  time->tm_min = min;
  time->tm_hour = hour;
  time->tm_mday = mday;
  time->tm_wday = wday;
  time->tm_mon = mon - 1;
  time->tm_year = year + 100;     // 2000..2099
  time->tm_isdst = -1;
  return true;
}

bool RTC_DS32::set(tm* time){
  uint8_t b[7];
  b[0] = int2bcd(time->tm_sec);
  b[1] = int2bcd(time->tm_min);
  b[2] = int2bcd(time->tm_hour);          // force 24-hour mode (bit 6 = 0)
  b[3] = int2bcd((time->tm_wday % 7) + 1);
  b[4] = int2bcd(time->tm_mday);
  b[5] = int2bcd(time->tm_mon + 1);
  b[6] = int2bcd(time->tm_year % 100);
  return i2c_write_regs(_w, _addr, 0x00, b, sizeof(b));
}
