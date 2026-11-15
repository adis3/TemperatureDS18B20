#pragma once
#include "OneWire.h"
#define DEVICE_DISCONNECTED_C -127
class DallasTemperature {
 public:
  explicit DallasTemperature(OneWire* wire) : bus_(wire->bus()) {}
  void begin() { mock::tick(bus_); }
  void setAutoSaveScratchPad(bool enabled) { bus_.auto_save = enabled; }
  void setWaitForConversion(bool enabled) { bus_.wait_for_conversion = enabled; }
  uint8_t getResolution(const uint8_t* rom) {
    mock::tick(bus_);
    const auto* device = mock::find(bus_, rom);
    return device && device->readable ? device->resolution : 0;
  }
  bool readPowerSupply(const uint8_t* rom) {
    mock::tick(bus_);
    const auto* device = mock::find(bus_, rom);
    return device && device->parasite;
  }
  bool setResolution(const uint8_t* rom, uint8_t resolution) {
    mock::tick(bus_);
    auto* device = mock::find(bus_, rom);
    if (!device || !bus_.resolution_ok) return false;
    if (!bus_.resolution_write_noop) device->resolution = resolution;
    return true;
  }
  float getTempC(const uint8_t* rom) {
    mock::tick(bus_);
    ++bus_.reads;
    const auto* device = mock::find(bus_, rom);
    if (!device || !device->readable) return DEVICE_DISCONNECTED_C;
    const uint16_t duration = device->resolution == 9 ? 94 :
        device->resolution == 10 ? 188 : device->resolution == 11 ? 375 : 750;
    if (!device->converted ||
        static_cast<uint32_t>(mock::now - device->converted_at) < duration) return 85;
    return device->temperature;
  }
 private:
  mock::Bus& bus_;
};
