#pragma once
#include "MockBus.h"
class OneWire {
 public:
  explicit OneWire(uint8_t pin) : bus_(mock::at(pin)), index_(0) {}
  mock::Bus& bus() { return bus_; }
  static uint8_t crc8(const uint8_t* data, uint8_t length) {
    uint8_t crc = 0;
    while (length--) {
      uint8_t input = *data++;
      for (uint8_t bit = 0; bit < 8; ++bit) {
        const uint8_t mix = (crc ^ input) & 1;
        crc >>= 1;
        if (mix) crc ^= 0x8C;
        input >>= 1;
      }
    }
    return crc;
  }
  void reset_search() { mock::tick(bus_); index_ = 0; }
  bool search(uint8_t* rom) {
    mock::tick(bus_);
    while (index_ < bus_.devices.size()) {
      const auto& device = bus_.devices[index_++];
      if (!device.present) continue;
      memcpy(rom, device.rom.data(), 8);
      return true;
    }
    return false;
  }
  uint8_t reset() {
    mock::tick(bus_);
    if (!bus_.reset_ok) return 0;
    for (const auto& device : bus_.devices) if (device.present) return 1;
    return 0;
  }
  void skip() { mock::tick(bus_); }
  void write(uint8_t command, uint8_t power = 0) {
    mock::tick(bus_);
    if (command == 0x44 && power == 0) {
      ++bus_.commands;
      bus_.command_at = mock::now;
      for (auto& device : bus_.devices) {
        if (!device.present) continue;
        device.converted = true;
        device.converted_at = mock::now;
      }
    }
  }
 private:
  mock::Bus& bus_;
  size_t index_;
};
