#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <vector>
#include <array>
#include <map>

namespace mock {
struct Device {
  std::array<uint8_t, 8> rom;
  uint8_t resolution = 12;
  float temperature = 20;
  bool present = true;
  bool readable = true;
  bool parasite = false;
  bool converted = false;
  uint32_t converted_at = 0;
};
struct Bus {
  std::vector<Device> devices;
  uint32_t command_at = 0;
  uint32_t cost = 0;
  unsigned operations = 0;
  unsigned commands = 0;
  unsigned reads = 0;
  bool reset_ok = true;
  bool resolution_ok = true;
  bool resolution_write_noop = false;
  bool auto_save = true;
  bool wait_for_conversion = true;
};
extern uint32_t now;
extern std::map<uint8_t, Bus> buses;
inline Bus& at(uint8_t pin) { return buses[pin]; }
inline void tick(Bus& bus) { ++bus.operations; now += bus.cost; }
inline Device* find(Bus& bus, const uint8_t* rom) {
  for (auto& device : bus.devices)
    if (device.present && memcmp(device.rom.data(), rom, 8) == 0) return &device;
  return nullptr;
}
}
