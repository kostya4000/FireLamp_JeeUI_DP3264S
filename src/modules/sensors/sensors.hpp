/*
 *  InfoClock - ESP8266 based informeter/wall-clock
 *  ESP8266 contoller uses Max72xx modules as a display
 *  Internal/external sensors/message brokers could be used as an information source
 *
 *  Author      : Emil Muratov
 *
 *  This file        : sensors.h
 *  This file Author : Emil Muratow
 *
 *  Description      : sensors poller/parser
 *
*/

#pragma once
#include "modules/mod_manager.hpp"
#include <memory>
#include <Wire.h>

//Baro sensor
//#include <EnvironmentCalculations.h>
#include <BME280.h>       //https://github.com/finitespace/BME280
// SGP30 gas sensor
#include <SparkFun_SGP30_Arduino_Library.h>

// BME280 driver over an arbitrary TwoWire bus (the stock BME280I2C hardcodes
// the global Wire object, which makes I2C-1 impossible).
class BME280_Wire : public BME280 {
  TwoWire* _w{nullptr};
  uint8_t _addr{0x76};
protected:
  bool WriteRegister(uint8_t addr, uint8_t data) override;
  bool ReadRegister(uint8_t addr, uint8_t data[], uint8_t length) override;
public:
  BME280_Wire(TwoWire* w, uint8_t addr = 0x76) : BME280(Settings()), _w(w), _addr(addr) {}
};

// Compact HTU2x / SHT2x / Si70xx driver over an arbitrary TwoWire bus.
// Uses NOHOLD measurements (the sensor does not stretch SCL) so a stalled
// conversion cannot lock the whole bus.
class SHTxxDriver {
  TwoWire* _w{nullptr};
  uint8_t _addr{0x40};
  uint8_t _model{5};        // same numbering as the WebUI: 0 HTU2x, 1 SHT2x, 2 Si700x, 3 Si701x, 4 Si702x, 5 auto
  bool probeAddr(uint8_t addr);
  bool writeBytes(const uint8_t* data, size_t n);
  bool readBytes(uint8_t* data, size_t n);
  bool readRaw(uint8_t cmd, uint16_t delay_ms, uint16_t& raw);
  uint16_t readDeviceID();
public:
  bool begin(TwoWire* w, uint8_t model);
  bool read(float& temp, float& rh);
};

// sensors types enum
enum class sensor_t{
  na,           // not available
  bosch_bme,
  bosch_bmp,
  si7021,
  sgp30
};

class GenericSensor {

protected:
  sensor_t stype{sensor_t::na};

  // poll rate in seconds
  uint32_t poll_rate{10};
  // last poll tstamp
  uint32_t last_poll_tstamp{0};
  // last initialization retry tstamp (offline recovery)
  uint32_t last_retry_tstamp{0};
  // shows if sensor's health is OK
  bool online{false};

  // sensor's mnemonic description, i.e. "room", "outdoor" etc...
  std::string descr;

  // manual temperature correction in Celsius
  float temp_offset{0.0f};

  // textq receiver
  uint8_t scroller_id{0};
  const uint32_t message_id;

public:
  // sensor unique id
  const int32_t id;
  // I2C bus number (0 or 1)
  uint8_t bus{0};

  GenericSensor(int32_t id) : message_id(random()), id(id) {}

	/**
	 * @brief load configuration from a json object
	 * method should be implemented in derived class to process
	 * class specific json object.
   * This is the first method that should called on derived class instantiation
	 * @param cfg 
	 */
	virtual void load_cfg(JsonVariantConst cfg) = 0;

  /**
   * @brief initialize sensor
   * this method should be called right after load_cfg()
   * 
   * @return true if sensor found/operational
   * @return false if failed to init sensor
   */
  virtual bool init() = 0;

  /**
   * @brief poll sensor and publish it's data to text sink if needed
   * executed once a second by sensor manager, will check sensor's
   * poll rate value and call poll() method when needed
   * Returns false if an I2C transaction failed (sensor marked offline).
   */
  bool run();

  /**
   * @brief returns 'true' if sensor is initialized and operational
   * offline sensors are not polled by sensor manager
   * 
   * @return true 
   * @return false 
   */
  bool getState(){ return online; }

  // temporary enable/disable sensor; going offline schedules a retry
  void setState(bool state){
    online = state;
    if (!state) last_retry_tstamp = millis();
  }

  // retry initialization now
  void markRetry(){ last_retry_tstamp = millis(); }
  uint32_t lastRetry() const { return last_retry_tstamp; }

protected:

  /**
   * @brief poll sensor and publish it's data to sink if needed
   * returns false on I2C / CRC / timeout error
   */
  virtual bool poll() = 0;

};



/**
 * @brief Maintains a pool of known sensors
 * loads/unloads sensor configurations
 * 
 */
class SensorManager : public GenericModule, public Task {
private:
  struct SensorSlot {
    bool enabled{false};
    uint8_t model{0};
    float temp_offset{0.0f};
    String descr;
    uint32_t rate{10};
    uint8_t stream{0};
    uint8_t bus{0};
  };

  SensorSlot _bosch;
  SensorSlot _sht;
  SensorSlot _sgp;
  bool _rtc_enabled{false};
  uint8_t _rtc_model{1};        // rtc_chip_t: 1=BM8563, 2=DS32xx, 3=DS1307
  uint8_t _rtc_bus{0};
  String _rtc_descr{"RTC Clock"};

  void _poll_sensors();
  void _recover_bus(uint8_t bus);

public:
  SensorManager();
  ~SensorManager();
  

  // pack class configuration into JsonObject
  void generate_cfg(JsonVariant cfg) const override;

  // load class configuration from JsonObject
  void load_cfg(JsonVariantConst cfg) override;

  void start() override;
  void stop() override;

private:
  using sensor_pt = std::unique_ptr<GenericSensor>;
  // sensors modules container    TODO: this container need a locking when controled over asyncWS!
  std::list<sensor_pt> _sensors;

};


/**
 * @brief Bosch BMP/BME sensor
 * 
 */
class Sensor_Bosch : public GenericSensor {
  std::unique_ptr<BME280_Wire> _bosch;
  // readings
 	float temp{0}, humidity{0}, pressure{0};

public:
  Sensor_Bosch(int32_t id) : GenericSensor(id) {}


	void load_cfg(JsonVariantConst cfg) override;

  bool init() override;

  bool poll() override;


  static float RHtoAbsolute (float relHumidity, float tempC);
  static uint16_t doubleToFixedPoint( double number);

};

/**
 * @brief SGP30 gas sensor
 * 
 */
class Sensor_SGP : public GenericSensor {
  uint32_t _pub_rate{10}, last_pub_tstamp{0};
  std::unique_ptr<SGP30> _sensor;
  // readings

public:
  Sensor_SGP(int32_t id) : GenericSensor(id) {}
  ~Sensor_SGP(){}

	void load_cfg(JsonVariantConst cfg) override;

  bool init() override;

  bool poll() override;
};

/**
 * @brief HTU2x/SHT2x/Si70xx sensor
 * 
 */
class Sensor_SiSHT : public GenericSensor {
  uint8_t _sensor_model{5};
  SHTxxDriver _sensor;
  // readings
 	float temp{0}, humidity{0};

public:
  Sensor_SiSHT(int32_t id) : GenericSensor(id) {}

	void load_cfg(JsonVariantConst cfg) override;

  bool init() override;

  bool poll() override;
};
