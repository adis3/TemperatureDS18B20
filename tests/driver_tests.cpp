#include "TemperatureDS18B20.h"
#include "MockBus.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

uint32_t mock::now = 0;
std::map<uint8_t, mock::Bus> mock::buses;
unsigned long millis() { return mock::now; }
using Status = TemperatureBase::Status;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #x); return false; } } while (false)

static_assert(!std::is_copy_constructible<TemperatureDS18B20Bus>::value, "bus cannot be copied");
static_assert(!std::is_move_constructible<TemperatureDS18B20Bus>::value, "bus cannot be moved");
static_assert(!std::is_copy_constructible<TemperatureDS18B20>::value, "sensor cannot be copied");
static_assert(!std::is_move_constructible<TemperatureDS18B20>::value, "sensor cannot be moved");

struct Event { LogLevel level; std::string source; std::string message; };
class Logger : public ILogger {
 public:
  std::vector<Event> events;
  TemperatureDS18B20Bus* reenter = nullptr;
  void Log(LogLevel level, const char* source, const char* message) override {
    events.push_back({level, source, message});
    if (reenter) { reenter->Update(mock::now); reenter->Begin(); }
  }
  bool has(LogLevel level, const std::string& message, const char* source = nullptr) const {
    for (const auto& event : events)
      if (event.level == level && event.message == message &&
          (!source || event.source == source)) return true;
    return false;
  }
  size_t count(LogLevel level, const char* fragment) const {
    size_t count = 0;
    for (const auto& event : events)
      if (event.level == level && event.message.find(fragment) != std::string::npos) ++count;
    return count;
  }
};

mock::Device device(uint8_t id, uint8_t bits = 12, float temperature = 20) {
  mock::Device result;
  result.rom = {{0x28, id, 0, 0, 0, 0, 0, 0}};
  result.rom[7] = OneWire::crc8(result.rom.data(), 7);
  result.resolution = bits;
  result.temperature = temperature;
  return result;
}
void reset() { mock::buses.clear(); mock::now = 0; }
void update(TemperatureDS18B20Bus& bus, uint32_t time) { mock::now = time; bus.Update(time); }
void finish(TemperatureDS18B20Bus& bus) {
  update(bus, mock::at(bus.GetPin()).command_at + bus.GetConversionWaitMs());
}
void startNext(TemperatureDS18B20Bus& bus) { ++mock::now; bus.Update(mock::now); }
void countCallback(const TemperatureBase&, const TemperatureBase::State&, void* opaque) {
  ++*static_cast<unsigned*>(opaque);
}

bool pasteableRomLogs() {
  reset();
  {
    auto& physical = mock::at(8);
    // This declaration is the same initializer that should appear in the log.
    constexpr uint8_t kUnregisteredAddress[8] =
        {0x28, 0xFF, 0x0B, 0xEB, 0x70, 0x14, 0x04, 0xBC};
    auto unregistered = device(2, 9, 125);
    std::copy(kUnregisteredAddress, kUnregisteredAddress + 8, unregistered.rom.begin());
    physical.devices = {device(1, 9, -5.25f), unregistered};
    const std::string selected = "{0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x29}";
    const std::string other = "{0x28, 0xFF, 0x0B, 0xEB, 0x70, 0x14, 0x04, 0xBC}";
    Logger logger;
    TemperatureDS18B20Bus bus(8, &logger, "Room bus");
    TemperatureDS18B20 sensor(bus, nullptr, nullptr, "Room", 0, 0);
    CHECK(bus.Begin());
    CHECK(logger.has(LogLevel::Info, "DS18B20 bound ROM=" + selected));
    CHECK(logger.has(LogLevel::Warning, "Allocated DS18B20 ROM=" + selected + " sensor objects=1"));
    CHECK(logger.has(LogLevel::Warning, "Unallocated DS18B20 ROM=" + other + " sensor objects=0",
                     "DS18B20Bus 'Room bus' pin=8"));
    CHECK(logger.has(LogLevel::Warning,
                     "Automatic selection ambiguous: 2 ROMs; using ROM=" + selected));
    update(bus, 0);
    finish(bus);
    CHECK(logger.has(LogLevel::Warning, "ROM=" + selected + " allocation=allocated to 'Room' raw temperature=-5.25 C"));
    CHECK(logger.has(LogLevel::Warning, "ROM=" + other + " allocation=unallocated raw temperature=125.00 C"));
    physical.devices[0].temperature = std::numeric_limits<float>::quiet_NaN();
    startNext(bus);
    finish(bus);
    CHECK(logger.has(LogLevel::Warning, "ROM=" + selected + " allocation=allocated to 'Room' raw temperature=unavailable C"));
    CHECK(logger.has(LogLevel::Error, "DS18B20 pin=8 ROM=" + selected +
                     ": non-finite, device error, or outside -55..125 C"));
    physical.devices[0].present = false;
    startNext(bus);
    CHECK(logger.has(LogLevel::Error, "DS18B20 pin=8 ROM=" + selected +
                     ": selected/configured sensor missing or scratchpad unreadable"));
  }
  reset();
  {
    Logger logger;
    TemperatureDS18B20Bus bus(255, &logger);
    const auto configured_address = device(1).rom;
    TemperatureDS18B20 automatic(bus), configured(bus, configured_address.data());
    CHECK(!bus.Begin());
    CHECK(logger.has(LogLevel::Error,
                     "DS18B20 pin=255 ROM=unselected: No DS18B20 responds on the bus"));
    CHECK(logger.has(LogLevel::Error,
                     "DS18B20 pin=255 ROM={0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x29}"
                     ": No DS18B20 responds on the bus"));
  }
  return true;
}

bool allocationAwareDiagnostics() {
  reset();
  auto& physical = mock::at(8);
  physical.devices = {device(1, 9, 25), device(2, 9, 27)};
  const auto second_rom = physical.devices[1].rom;
  Logger logger;
  TemperatureDS18B20Bus bus(8, &logger, "Room bus");
  TemperatureDS18B20 automatic(bus, nullptr, nullptr, "Room", 0, 0);
  const char* summary = "2 physical DS18B20(s), 1 sensor object(s); tracked: 1 allocated, 1 unallocated";
  CHECK(bus.Begin());
  CHECK(logger.has(LogLevel::Warning, summary));
  CHECK(automatic.GetAddress()[1] == 1);
  CHECK(logger.count(LogLevel::Warning, "Allocated DS18B20 ROM=") == 1);
  CHECK(logger.count(LogLevel::Warning, "Unallocated DS18B20 ROM=") == 1);
  logger.events.clear();
  update(bus, 0);
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "allocation=allocated to 'Room' raw temperature=25.00 C") == 1);
  CHECK(logger.count(LogLevel::Warning, "allocation=unallocated raw temperature=27.00 C") == 1);
  CHECK(logger.count(LogLevel::Debug, "raw temperature=") == 0);
  CHECK(automatic.GetState().status == Status::Ok);

  // Fully allocate the bus: the same physical reading messages return to Debug.
  std::unique_ptr<TemperatureDS18B20> second(
      new TemperatureDS18B20(bus, second_rom.data(), nullptr, nullptr, 0, 0));
  logger.events.clear();
  CHECK(second->Begin());
  CHECK(logger.has(LogLevel::Info,
                   "2 physical DS18B20(s), 2 sensor object(s); tracked: 2 allocated, 0 unallocated"));
  CHECK(logger.count(LogLevel::Warning, "") == 1);  // Existing automatic ambiguity only.
  startNext(bus);
  finish(bus);
  CHECK(logger.count(LogLevel::Debug, "allocation=allocated to ") == 2);
  CHECK(logger.count(LogLevel::Warning, "raw temperature=") == 0);

  // Removing an owner during conversion updates raw allocation immediately.
  logger.events.clear();
  startNext(bus);
  second.reset();
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "allocation=allocated to ") == 1);
  CHECK(logger.count(LogLevel::Warning, "allocation=unallocated raw temperature=") == 1);
  logger.events.clear();
  startNext(bus);
  finish(bus);
  CHECK(logger.has(LogLevel::Warning, summary));

  // Two automatic aliases do not allocate the second physical ROM.
  std::unique_ptr<TemperatureDS18B20> alias(new TemperatureDS18B20(bus, nullptr, nullptr, "Room alias"));
  logger.events.clear();
  CHECK(alias->Begin());
  CHECK(logger.has(LogLevel::Warning,
                   "2 physical DS18B20(s), 2 sensor object(s); tracked: 1 allocated, 1 unallocated"));
  CHECK(logger.count(LogLevel::Warning, "sensor objects=2") == 1);
  startNext(bus);
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "allocation=allocated to ") == 2);
  CHECK(logger.count(LogLevel::Warning, "allocation=allocated to 'Room' raw temperature=") == 1);
  CHECK(logger.count(LogLevel::Warning, "allocation=allocated to 'Room alias' raw temperature=") == 1);
  CHECK(logger.count(LogLevel::Warning, "allocation=unallocated raw temperature=") == 1);

  // Explicit objects follow the same rule, including three physical/two objects.
  alias.reset();
  second.reset(new TemperatureDS18B20(bus, second_rom.data(), nullptr, nullptr, 0, 0));
  CHECK(second->Begin());
  physical.devices.push_back(device(3, 9, 30));
  logger.events.clear();
  startNext(bus);
  finish(bus);
  CHECK(logger.has(LogLevel::Warning,
                   "3 physical DS18B20(s), 2 sensor object(s); tracked: 2 allocated, 1 unallocated"));
  CHECK(logger.count(LogLevel::Warning, "allocation=allocated to ") == 2);
  CHECK(logger.count(LogLevel::Warning, "allocation=unallocated raw temperature=") == 1);
  CHECK(logger.count(LogLevel::Debug, "raw temperature=") == 0);

  // Disabling raw diagnostics preserves inventory warnings, without extra reads.
  bus.SetBusDiagnostics(false);
  physical.devices[2] = device(4, 9, 31);
  logger.events.clear();
  const unsigned reads = physical.reads;
  startNext(bus);
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "Unallocated DS18B20 ROM=") == 1);
  CHECK(logger.count(LogLevel::Warning, "Allocated DS18B20 ROM=") == 2);
  CHECK(logger.count(LogLevel::Warning, "raw temperature=") == 0);
  CHECK(logger.count(LogLevel::Debug, "raw temperature=") == 0);
  CHECK(physical.reads - reads == 2);
  return true;
}

bool namedOwnerDiagnostics() {
  reset();
  auto& physical = mock::at(8);
  physical.devices = {device(1, 9, -55), device(2, 9, 125)};
  const auto selected_rom = physical.devices[0].rom;
  const std::string rom = "{0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x29}";
  const std::string long_name(60, 'L'), boundary_name(50, 'B');
  Logger logger;
  TemperatureDS18B20Bus bus(8, &logger, "Room bus");
  TemperatureDS18B20 room(bus, selected_rom.data(), nullptr, "Room");
  TemperatureDS18B20 long_alias(bus, selected_rom.data(), nullptr, long_name.c_str());
  TemperatureDS18B20 boundary_alias(bus, selected_rom.data(), nullptr, boundary_name.c_str());
  TemperatureDS18B20 unnamed(bus, selected_rom.data()), empty_name(bus, selected_rom.data(), nullptr, "");
  CHECK(bus.Begin());
  logger.events.clear();
  update(bus, 0);
  finish(bus);
  CHECK(logger.has(LogLevel::Warning,
                   "ROM=" + rom + " allocation=allocated to 'Room' raw temperature=-55.00 C"));
  CHECK(logger.has(LogLevel::Warning,
                   "ROM=" + rom + " allocation=allocated to '" + std::string(50, 'L') +
                   "...' raw temperature=-55.00 C"));
  CHECK(logger.has(LogLevel::Warning,
                   "ROM=" + rom + " allocation=allocated to '" + boundary_name +
                   "' raw temperature=-55.00 C"));
  CHECK(logger.count(LogLevel::Warning,
                     "allocation=allocated to 'missing name' raw temperature=-55.00 C") == 2);
  CHECK(logger.count(LogLevel::Warning, "allocation=unallocated raw temperature=125.00 C") == 1);
  CHECK(logger.count(LogLevel::Warning, "raw temperature=") == 6);
  CHECK(physical.reads == 2);  // Each ROM is read once, independent of alias count.
  CHECK(room.GetState().status == Status::Ok && long_alias.GetState().status == Status::Ok);
  CHECK(boundary_alias.GetState().status == Status::Ok && unnamed.GetState().status == Status::Ok);
  CHECK(empty_name.GetState().status == Status::Ok);
  return true;
}

bool twoExplicitSensors() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1, 9, 10), device(2, 12, 40)};
  const auto a = physical.devices[0].rom, b = physical.devices[1].rom;
  Logger logger;
  TemperatureDS18B20Bus bus(2, &logger);
  TemperatureDS18B20 first(bus, a.data()), second(bus, b.data());
  unsigned first_calls = 0, second_calls = 0;
  CHECK(first.OnUpdate(countCallback, &first_calls));
  CHECK(second.OnUpdate(countCallback, &second_calls));
  CHECK(bus.Begin());
  CHECK(bus.GetSensorCount() == 2 && bus.GetDeviceCount() == 2);
  CHECK(logger.count(LogLevel::Warning, "") == 0);
  update(bus, 0);
  first.Update(0);
  second.Update(0);
  CHECK(physical.commands == 1);
  CHECK(bus.GetConversionWaitMs() == 752);
  const unsigned operations = physical.operations;
  update(bus, 751);
  CHECK(physical.operations == operations);
  finish(bus);
  first.Update(mock::now);
  second.Update(mock::now);
  CHECK(physical.reads == 2);
  CHECK(first_calls == 1 && second_calls == 1);
  CHECK(first.GetState().reading.temperatureC == 10);
  CHECK(second.GetState().reading.temperatureC == 40);
  CHECK(logger.count(LogLevel::Warning, "") == 0);
  return true;
}

bool automaticSelectionAndOwnership() {
  reset();
  auto& physical = mock::at(2);
  auto bad = device(0);
  bad.rom[7] ^= 1;
  auto other = device(0);
  other.rom[0] = 0x10;
  other.rom[7] = OneWire::crc8(other.rom.data(), 7);
  physical.devices = {device(7), bad, other, device(2)};
  Logger logger;
  TemperatureDS18B20Bus bus(2, &logger);
  TemperatureDS18B20 automatic(bus), alias(bus);
  auto fixed_rom = device(7).rom;
  TemperatureDS18B20 fixed(bus, fixed_rom.data());
  fixed_rom[1] = 99;
  CHECK(!automatic.GetAddress() && !automatic.GetAddress(nullptr));
  CHECK(bus.Begin());
  CHECK(bus.GetDeviceCount() == 2);
  CHECK(automatic.GetAddress()[1] == 2 && alias.GetAddress()[1] == 2);
  CHECK(fixed.GetAddress()[1] == 7);
  CHECK(logger.count(LogLevel::Warning, "Automatic selection ambiguous") == 2);
  std::reverse(physical.devices.begin(), physical.devices.end());
  update(bus, 0);
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "Automatic selection ambiguous") == 2);
  CHECK(physical.reads == 2);
  TemperatureDS18B20 invalid(bus, bad.rom.data());
  CHECK(!invalid.Begin());
  CHECK(invalid.GetState().status == Status::HardwareError);
  CHECK(fixed.IsReady());
  return true;
}

bool noDeviceAndPartialFailure() {
  reset();
  auto& physical = mock::at(2);
  Logger logger;
  TemperatureDS18B20Bus bus(2, &logger);
  TemperatureDS18B20 automatic(bus);
  CHECK(!bus.Begin());
  CHECK(!automatic.GetAddress());
  update(bus, 0);
  CHECK(physical.commands == 0);
  const size_t errors = logger.count(LogLevel::Error, "No DS18B20");
  update(bus, 500);
  CHECK(logger.count(LogLevel::Error, "No DS18B20") == errors);
  physical.devices = {device(1)};
  update(bus, 1000);
  finish(bus);
  CHECK(automatic.GetState().status == Status::Ok);
  CHECK(logger.count(LogLevel::Info, "recovered") >= 1);
  const auto missing_rom = device(2).rom;
  TemperatureDS18B20 missing(bus, missing_rom.data());
  CHECK(!missing.Begin());
  CHECK(automatic.IsReady());
  update(bus, 2000);
  finish(bus);
  CHECK(automatic.GetState().status == Status::Ok);
  CHECK(missing.GetState().status == Status::HardwareError);
  physical.devices.push_back(device(2, 12, 30));
  update(bus, 3000);
  finish(bus);
  CHECK(missing.GetState().status == Status::Ok);
  CHECK(missing.GetState().reading.temperatureC == 30);
  CHECK(logger.count(LogLevel::Warning, "Unallocated DS18B20 ROM=") == 0);
  return true;
}

bool stableIdentityAndTargetedBegin() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(5), device(9)};
  TemperatureDS18B20Bus bus(2);
  TemperatureDS18B20 first(bus), second(bus);
  CHECK(first.Begin());  // First sensor initializes every registered object.
  CHECK(second.IsReady());
  update(bus, 0);
  const unsigned operations = physical.operations;
  CHECK(!first.Begin() && !bus.Begin());
  CHECK(physical.operations == operations);
  finish(bus);
  physical.devices.push_back(device(1));
  update(bus, 1000);
  finish(bus);
  CHECK(first.GetAddress()[1] == 5 && second.GetAddress()[1] == 5);
  CHECK(first.Begin());  // Only first reselects the newly lowest ROM.
  CHECK(first.GetAddress()[1] == 1 && second.GetAddress()[1] == 5);
  physical.devices[0].present = false;
  update(bus, 2000);
  finish(bus);
  CHECK(first.GetState().status == Status::Ok);
  CHECK(second.GetState().status == Status::Disconnected);
  CHECK(second.GetAddress()[1] == 5);
  return true;
}

bool topologyWarningsAndSnapshot() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1), device(2)};
  const auto a = device(1).rom, b = device(2).rom;
  Logger logger;
  TemperatureDS18B20Bus bus(2, &logger);
  TemperatureDS18B20 first(bus, a.data()), second(bus, b.data());
  CHECK(bus.Begin());
  update(bus, 0);
  physical.devices.push_back(device(3, 12, 99));  // Attached after the broadcast.
  finish(bus);
  CHECK(physical.reads == 2);  // No stale read of the newly attached ROM.
  update(bus, 1000);
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "Unallocated DS18B20 ROM=") == 1);
  const size_t warnings = logger.count(LogLevel::Warning, "Unallocated DS18B20 ROM=");
  update(bus, 2000);
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "Unallocated DS18B20 ROM=") == warnings);
  physical.devices[2] = device(4);
  update(bus, 3000);
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "Unallocated DS18B20 ROM=") == 2);
  std::reverse(physical.devices.begin(), physical.devices.end());
  update(bus, 4000);
  finish(bus);
  CHECK(logger.count(LogLevel::Warning, "Unallocated DS18B20 ROM=") == 2);
  return true;
}

bool aliasCalibrationAndResolution() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1, 9, 10)};
  Logger logger;
  TemperatureDS18B20Bus bus(2, &logger);
  TemperatureDS18B20 first(bus, nullptr, nullptr, "first", 9, 0);
  TemperatureDS18B20 second(bus, nullptr, nullptr, "second", 12, 0);
  const TemperatureBase::CalibrationPoint first_table[] = {{10, 12}};
  const TemperatureBase::CalibrationPoint second_table[] = {{10, 15}};
  CHECK(first.SetCalibration(first_table));
  CHECK(second.SetCalibration(second_table));
  CHECK(second.SetValidInterval(0, 20));
  CHECK(bus.Begin());
  CHECK(first.GetEffectiveResolution() == 12 && second.GetEffectiveResolution() == 12);
  CHECK(logger.count(LogLevel::Warning, "highest resolution") == 1);
  CHECK(!physical.auto_save && !physical.wait_for_conversion);
  update(bus, 0);
  finish(bus);
  CHECK(physical.reads == 1);
  CHECK(first.GetState().reading.temperatureC == 12);
  CHECK(second.GetState().reading.temperatureC == 15);
  CHECK(first.IsUsable(mock::now, 1000));
  CHECK(!first.IsUsable(mock::now + 1001, 1000));
  physical.devices[0].temperature = 30;
  startNext(bus);
  finish(bus);
  CHECK(first.GetState().reading.temperatureC == 32);
  CHECK(second.GetState().status == Status::ReadingOutOfRange);
  CHECK(second.GetState().reading.temperatureC == 15);
  CHECK(logger.count(LogLevel::Warning, "highest resolution") == 1);
  return true;
}

bool resolutionBoundaries() {
  const uint16_t waits[] = {96, 190, 377, 752};
  for (uint8_t bits = 9; bits <= 12; ++bits) {
    reset();
    auto& physical = mock::at(2);
    physical.devices = {device(1, bits, -5.25f)};
    TemperatureDS18B20Bus bus(2);
    TemperatureDS18B20 sensor(bus);
    CHECK(bus.Begin());
    update(bus, 0);
    CHECK(bus.GetConversionWaitMs() == waits[bits - 9]);
    const unsigned operations = physical.operations;
    update(bus, waits[bits - 9] - 1);
    CHECK(physical.operations == operations && !sensor.GetState().hasReading);
    finish(bus);
    CHECK(sensor.GetState().reading.temperatureC == -5.25f);
  }
  return true;
}

bool preparationClockAndRollover() {
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9)};
    TemperatureDS18B20Bus bus(2);
    TemperatureDS18B20 sensor(bus);
    CHECK(bus.Begin());
    physical.cost = 20;
    update(bus, 100);
    const uint32_t start = physical.command_at;
    CHECK(start > 100);
    physical.cost = 0;
    const unsigned operations = physical.operations;
    mock::now = start;
    bus.Update(101);  // Old loop timestamp cannot shorten actual clock wait.
    CHECK(physical.operations == operations);
    update(bus, start + 95);
    CHECK(!sensor.GetState().hasReading);
    update(bus, start + 96);
    CHECK(sensor.GetState().status == Status::Ok);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1)};
    TemperatureDS18B20Bus bus(2);
    TemperatureDS18B20 sensor(bus);
    CHECK(bus.Begin());
    const uint32_t near_wrap = UINT32_MAX - 300;
    update(bus, near_wrap);
    update(bus, near_wrap + 751);
    CHECK(!sensor.GetState().hasReading);
    update(bus, near_wrap + 752);
    CHECK(sensor.GetState().status == Status::Ok);
    update(bus, near_wrap + 999);
    CHECK(physical.commands == 1);
    update(bus, near_wrap + 1000);
    CHECK(physical.commands == 2);
  }
  return true;
}

bool independentBusesAndDuplicatePin() {
  reset();
  {
    mock::at(2).devices = {device(1, 9, 10)};
    mock::at(3).devices = {device(2, 12, 30)};
    TemperatureDS18B20Bus first_bus(2), second_bus(3);
    TemperatureDS18B20 first(first_bus), second(second_bus);
    CHECK(first_bus.Begin() && second_bus.Begin());
    update(first_bus, 0);
    update(second_bus, 0);
    finish(first_bus);
    CHECK(first.GetState().status == Status::Ok);
    CHECK(!second.GetState().hasReading && second_bus.IsConversionPending());
    second_bus.Update(mock::now);
    finish(second_bus);
    CHECK(second.GetState().reading.temperatureC == 30);
    mock::at(2).devices[0].present = false;
    update(first_bus, 1000);
    update(second_bus, 1000);
    finish(second_bus);
    CHECK(first.GetState().status == Status::Disconnected);
    CHECK(second.GetState().status == Status::Ok);
  }
  reset();
  {
    mock::at(2).devices = {device(1)};
    Logger logger;
    TemperatureDS18B20Bus first_bus(2, &logger), duplicate(2, &logger);
    TemperatureDS18B20 first(first_bus), second(duplicate);
    CHECK(!first_bus.Begin() && !duplicate.Begin());
    CHECK(mock::at(2).commands == 0);
    CHECK(logger.count(LogLevel::Error, "More than one bus manager") >= 1);
  }
  return true;
}

bool readFailureRecoveryAndPresence() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1), device(2)};
  const auto a = device(1).rom, b = device(2).rom;
  Logger logger;
  TemperatureDS18B20Bus bus(2, &logger);
  TemperatureDS18B20 first(bus, a.data()), second(bus, b.data());
  CHECK(bus.Begin());
  update(bus, 0);
  finish(bus);
  update(bus, 1000);
  physical.devices[0].readable = false;
  finish(bus);
  CHECK(first.GetState().status == Status::Disconnected);
  CHECK(first.GetState().hasReading && second.GetState().status == Status::Ok);
  physical.devices[0].readable = true;
  update(bus, 2000);
  finish(bus);
  CHECK(first.GetState().status == Status::Ok);
  CHECK(logger.count(LogLevel::Info, "fresh reading accepted") == 1);
  physical.reset_ok = false;
  update(bus, 3000);
  CHECK(!bus.IsConversionPending());
  const size_t errors = logger.count(LogLevel::Error, "No presence pulse");
  update(bus, 4000);
  CHECK(logger.count(LogLevel::Error, "No presence pulse") == errors);
  return true;
}

bool powerCapacityAndConfigurationErrors() {
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1), device(2)};
    physical.devices[1].parasite = true;
    Logger logger;
    TemperatureDS18B20Bus bus(2, &logger);
    TemperatureDS18B20 sensor(bus, nullptr, nullptr, nullptr, 4, 1);
    CHECK(!bus.Begin() && !sensor.GetAddress());
    CHECK(physical.commands == 0);
    physical.devices[1].parasite = false;
    CHECK(bus.Begin());
    CHECK(sensor.GetEffectiveResolution() == 12);
    CHECK(logger.count(LogLevel::Warning, "Invalid DS18B20 resolution") >= 1);
    physical.devices[1].parasite = true;
    update(bus, 0);
    CHECK(physical.commands == 0);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 12)};
    physical.resolution_ok = false;
    TemperatureDS18B20Bus bus(2);
    TemperatureDS18B20 sensor(bus, nullptr, nullptr, nullptr, 9, 1);
    CHECK(!bus.Begin() && !sensor.IsReady());
    physical.resolution_ok = true;
    physical.resolution_write_noop = true;
    CHECK(!sensor.Begin());
    physical.resolution_write_noop = false;
    CHECK(sensor.Begin());
  }
  reset();
  {
    auto& physical = mock::at(2);
    for (uint8_t i = 0; i <= TemperatureDS18B20Bus::kMaxDevices; ++i)
      physical.devices.push_back(device(i));
    TemperatureDS18B20Bus bus(2);
    TemperatureDS18B20 sensor(bus);
    CHECK(!bus.Begin());
    CHECK(bus.GetDeviceCount() == 17);
    update(bus, 0);
    CHECK(physical.commands == 0);
  }
  return true;
}

bool physicalValidation() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1)};
  TemperatureDS18B20Bus bus(2);
  TemperatureDS18B20 sensor(bus, nullptr, nullptr, nullptr, 0, 0);
  CHECK(bus.Begin());
  const float accepted[] = {-55, 125, 85};
  for (float value : accepted) {
    physical.devices[0].temperature = value;
    startNext(bus);
    finish(bus);
    CHECK(sensor.GetState().status == Status::Ok);
    CHECK(sensor.GetState().reading.temperatureC == value);
  }
  const float invalid[] = {-127, -56, 126, std::numeric_limits<float>::quiet_NaN(),
      std::numeric_limits<float>::infinity()};
  for (float value : invalid) {
    physical.devices[0].temperature = value;
    startNext(bus);
    finish(bus);
    CHECK(sensor.GetState().status == (value == -127 ? Status::Disconnected : Status::InvalidReading));
    CHECK(sensor.GetState().reading.temperatureC == 85);
  }
  return true;
}

struct Reentry { TemperatureDS18B20* sensor; unsigned calls; bool begin_result; };
void recursiveCallback(const TemperatureBase&, const TemperatureBase::State&, void* opaque) {
  auto& context = *static_cast<Reentry*>(opaque);
  ++context.calls;
  context.begin_result = context.sensor->Begin();
  context.sensor->Update(mock::now);
}
bool reentryAndZeroInterval() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1)};
  Logger logger;
  TemperatureDS18B20Bus bus(2, &logger);
  TemperatureDS18B20 first(bus, nullptr, nullptr, nullptr, 0, 0);
  TemperatureDS18B20 second(bus, nullptr, nullptr, nullptr, 0, 0);
  Reentry context = {&first, 0, true};
  CHECK(first.OnUpdate(recursiveCallback, &context));
  logger.reenter = &bus;
  CHECK(bus.Begin());
  update(bus, 0);
  first.Update(0);
  second.Update(0);
  CHECK(physical.commands == 1);
  finish(bus);
  first.Update(mock::now);
  second.Update(mock::now);
  CHECK(context.calls == 1 && !context.begin_result);
  CHECK(physical.commands == 1 && physical.reads == 1);
  startNext(bus);
  CHECK(physical.commands == 2);
  return true;
}

bool registrationAndDestruction() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1), device(2)};
  const auto a = device(1).rom, b = device(2).rom;
  TemperatureDS18B20Bus bus(2);
  TemperatureDS18B20 first(bus, a.data());
  unsigned calls = 0;
  std::unique_ptr<TemperatureDS18B20> removed(new TemperatureDS18B20(bus, b.data()));
  CHECK(removed->OnUpdate(countCallback, &calls));
  CHECK(bus.Begin());
  update(bus, 0);
  removed.reset();  // Outside callbacks, while physical conversion is pending.
  CHECK(bus.GetSensorCount() == 1);
  finish(bus);
  CHECK(calls == 0 && first.GetState().status == Status::Ok);
  TemperatureDS18B20 late(bus, b.data());
  CHECK(late.Begin());
  update(bus, 1000);
  finish(bus);
  CHECK(late.GetState().status == Status::Ok);
  std::unique_ptr<TemperatureDS18B20Bus> temporary_bus(new TemperatureDS18B20Bus(3));
  TemperatureDS18B20 detached(*temporary_bus);
  temporary_bus.reset();
  CHECK(!detached.Begin());
  CHECK(!detached.GetAddress());
  CHECK(detached.GetState().status == Status::HardwareError);
  return true;
}

bool independentSensorIntervals() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1, 9, 10), device(2, 9, 20)};
  const auto a = physical.devices[0].rom, b = physical.devices[1].rom;
  TemperatureDS18B20Bus bus(2);
  bus.SetBusDiagnostics(false);
  TemperatureDS18B20 fast(bus, a.data(), nullptr, "fast", 0, 1);
  TemperatureDS18B20 slow(bus, b.data(), nullptr, "slow", 0, 3);
  TemperatureDS18B20 alias(bus, a.data(), nullptr, "alias", 0, 3);
  unsigned fast_calls = 0, slow_calls = 0, alias_calls = 0;
  CHECK(fast.OnUpdate(countCallback, &fast_calls));
  CHECK(slow.OnUpdate(countCallback, &slow_calls));
  CHECK(alias.OnUpdate(countCallback, &alias_calls));
  CHECK(bus.Begin());
  update(bus, 0);
  finish(bus);
  CHECK(physical.commands == 1 && physical.reads == 2);
  CHECK(fast_calls == 1 && slow_calls == 1 && alias_calls == 1);
  physical.devices[0].temperature = 11;
  physical.devices[1].temperature = 21;
  update(bus, 999);
  CHECK(physical.commands == 1);
  update(bus, 1000);
  finish(bus);
  CHECK(physical.commands == 2 && physical.reads == 3);
  CHECK(fast_calls == 2 && slow_calls == 1 && alias_calls == 1);
  CHECK(fast.GetState().reading.temperatureC == 11);
  CHECK(slow.GetState().reading.temperatureC == 20);
  CHECK(alias.GetState().reading.temperatureC == 10);
  update(bus, 2000);
  finish(bus);
  CHECK(physical.commands == 3 && physical.reads == 4);
  update(bus, 3000);
  finish(bus);
  CHECK(physical.commands == 4 && physical.reads == 6);
  CHECK(fast_calls == 4 && slow_calls == 2 && alias_calls == 2);
  CHECK(slow.GetState().reading.temperatureC == 21);
  CHECK(alias.GetState().reading.temperatureC == 11);
  return true;
}

bool applicationIntervalsAndCallbacks() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1, 9, 21.38f), device(2, 9, 20.88f)};
  const auto air_address = physical.devices[0].rom;
  const auto water_address = physical.devices[1].rom;
  TemperatureDS18B20Bus bus(2);
  bus.SetBusDiagnostics(false);
  constexpr uint32_t air_interval_s = 5;
  constexpr uint32_t water_interval_s = 15;
  TemperatureDS18B20 air(bus, air_address.data(), nullptr, "Air", air_interval_s);
  TemperatureDS18B20 water(bus, water_address.data(), nullptr, "Water", water_interval_s);
  unsigned air_calls = 0, second_air_calls = 0, water_calls = 0;
  CHECK(air.OnUpdate(countCallback, &air_calls));
  CHECK(air.OnUpdate(countCallback, &second_air_calls));
  CHECK(water.OnUpdate(countCallback, &water_calls));
  CHECK(bus.Begin());
  update(bus, 0);
  finish(bus);
  CHECK(air_calls == 1 && second_air_calls == 1 && water_calls == 1);
  update(bus, 4999);
  CHECK(physical.commands == 1);
  update(bus, 5000);
  finish(bus);
  CHECK(air_calls == 2 && second_air_calls == 2 && water_calls == 1);
  update(bus, 10000);
  finish(bus);
  CHECK(air_calls == 3 && second_air_calls == 3 && water_calls == 1);
  update(bus, 14999);
  CHECK(physical.commands == 3);
  update(bus, 15000);
  finish(bus);
  CHECK(air_calls == 4 && second_air_calls == 4 && water_calls == 2);
  return true;
}

bool continuousAndSlowSensor() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1, 9), device(2, 9)};
  const auto a = physical.devices[0].rom, b = physical.devices[1].rom;
  TemperatureDS18B20Bus bus(2);
  bus.SetBusDiagnostics(false);
  TemperatureDS18B20 fast(bus, a.data(), nullptr, nullptr, 0);
  TemperatureDS18B20 slow(bus, b.data(), nullptr, nullptr, 3);
  unsigned fast_calls = 0, slow_calls = 0;
  CHECK(fast.OnUpdate(countCallback, &fast_calls));
  CHECK(slow.OnUpdate(countCallback, &slow_calls));
  CHECK(bus.Begin());
  update(bus, 0);
  finish(bus);
  startNext(bus);
  finish(bus);
  startNext(bus);
  finish(bus);
  CHECK(fast_calls == 3 && slow_calls == 1);
  CHECK(physical.commands == 3 && physical.reads == 4);
  update(bus, 3000);
  finish(bus);
  CHECK(fast_calls == 4 && slow_calls == 2);
  CHECK(physical.commands == 4 && physical.reads == 6);
  return true;
}

bool dueDuringConversion() {
  reset();
  auto& physical = mock::at(2);
  physical.devices = {device(1, 12, 10), device(2, 12, 20)};
  const auto a = physical.devices[0].rom, b = physical.devices[1].rom;
  TemperatureDS18B20Bus bus(2);
  bus.SetBusDiagnostics(false);
  TemperatureDS18B20 first(bus, a.data(), nullptr, nullptr, 0, 1);
  CHECK(bus.Begin());
  update(bus, 0);
  finish(bus);
  TemperatureDS18B20 second(bus, b.data(), nullptr, nullptr, 0, 1);
  CHECK(second.Begin());
  update(bus, 800);
  CHECK(bus.IsConversionPending());
  update(bus, 1000);  // First becomes due while second is converting.
  CHECK(first.IsConversionPending());
  update(bus, 1552);
  CHECK(second.GetState().hasReading && physical.commands == 2);
  update(bus, 1553);
  CHECK(physical.commands == 3);
  finish(bus);
  CHECK(first.GetState().reading.temperatureC == 10);

  return true;
}

bool independentRetries() {
  reset();
  auto& physical = mock::at(2);
  const auto missing = device(2, 9, 25).rom;
  physical.devices = {device(1, 9)};
  TemperatureDS18B20Bus bus(2);
  bus.SetBusDiagnostics(false);
  TemperatureDS18B20 fast(bus, physical.devices[0].rom.data(), nullptr, nullptr, 0, 1);
  TemperatureDS18B20 slow(bus, missing.data(), nullptr, nullptr, 0, 3);
  CHECK(bus.Begin());
  update(bus, 0);
  finish(bus);
  CHECK(!slow.GetState().hasReading);
  physical.devices.push_back(device(2, 9, 25));
  update(bus, 1000);
  finish(bus);
  CHECK(!slow.GetState().hasReading);
  update(bus, 2000);
  finish(bus);
  CHECK(!slow.GetState().hasReading);
  update(bus, 3000);
  finish(bus);
  CHECK(slow.GetState().status == Status::Ok);
  CHECK(slow.GetState().reading.temperatureC == 25);
  return true;
}

bool secondsSamplingInterval() {
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1)};
    TemperatureDS18B20Bus bus(2);
    TemperatureDS18B20 sensor(bus, nullptr, nullptr, nullptr, 2);  // Whole seconds.
    CHECK(bus.Begin());
    update(bus, 0);
    finish(bus);  // Conversion time is included in the two-second period.
    CHECK(sensor.GetState().status == Status::Ok);
    update(bus, 1999);
    CHECK(physical.commands == 1);
    update(bus, 2000);
    CHECK(physical.commands == 2);
    finish(bus);
    update(bus, 3999);
    CHECK(physical.commands == 2);
    update(bus, 4000);
    CHECK(physical.commands == 3);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9)};
    Logger logger;
    // Without a clamp, converting this seconds value to ms would overflow.
    TemperatureDS18B20Bus bus(2, &logger);
    TemperatureDS18B20 sensor(bus, nullptr, nullptr, nullptr, UINT32_MAX);
    CHECK(bus.Begin());
    CHECK(logger.count(LogLevel::Warning, "Sample interval") == 1);
    update(bus, 0);
    finish(bus);
    const uint32_t maximum_ms = (UINT32_MAX / 1000UL) * 1000UL;
    update(bus, maximum_ms - 1);
    CHECK(physical.commands == 1);
    update(bus, maximum_ms);
    CHECK(physical.commands == 2);
    CHECK(logger.count(LogLevel::Warning, "Sample interval") == 1);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9)};
    Logger logger;
    TemperatureDS18B20Bus bus(2, &logger);
    TemperatureDS18B20 sensor(bus, nullptr, nullptr, nullptr, 0, UINT32_MAX / 1000UL);
    CHECK(bus.Begin());
    CHECK(logger.count(LogLevel::Warning, "Sample interval") == 0);
    update(bus, 0);
    finish(bus);
    const uint32_t maximum_ms = (UINT32_MAX / 1000UL) * 1000UL;
    update(bus, maximum_ms);
    CHECK(physical.commands == 2);
  }
  return true;
}

void recordStatus(const TemperatureBase&, const TemperatureBase::State& state, void* opaque) {
  static_cast<std::vector<Status>*>(opaque)->push_back(state.status);
}

void slowReadingCallback(const TemperatureBase&, const TemperatureBase::State& state, void*) {
  if (state.status == Status::Ok) mock::now += 50;
}

bool firstReadingTimeout() {
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9)};
    TemperatureDS18B20Bus bus(2);  // Default is 5 seconds.
    TemperatureDS18B20 sensor(bus, nullptr, nullptr, nullptr, 30);
    std::vector<Status> statuses;
    CHECK(sensor.OnUpdate(recordStatus, &statuses));
    CHECK(bus.Begin());
    update(bus, 4999);
    CHECK(sensor.GetState().status == Status::NoData);
    update(bus, 5000);
    CHECK(sensor.GetState().status == Status::Timeout);
    CHECK(!sensor.GetState().hasReading && statuses.size() == 1);
    finish(bus);
    CHECK(sensor.GetState().status == Status::Ok && sensor.GetState().hasReading);
    CHECK(statuses.size() == 2 && statuses[0] == Status::Timeout && statuses[1] == Status::Ok);
    update(bus, 10000);
    CHECK(sensor.GetState().status == Status::Ok);  // Not an ongoing freshness timeout.
  }
  reset();
  {
    mock::at(2).devices = {device(1, 12)};
    TemperatureDS18B20Bus bus(2, nullptr, nullptr, 0);
    TemperatureDS18B20 sensor(bus);
    CHECK(bus.Begin());
    update(bus, 10000);
    CHECK(sensor.GetState().status == Status::NoData);
    finish(bus);
    CHECK(sensor.GetState().status == Status::Ok);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9), device(2, 9)};
    auto address1 = physical.devices[0].rom;
    auto address2 = physical.devices[1].rom;
    TemperatureDS18B20Bus bus(2, nullptr, nullptr, 1);
    TemperatureDS18B20 first(bus, address1.data()), second(bus, address2.data());
    CHECK(bus.Begin());
    update(bus, 0);
    finish(bus);
    CHECK(first.GetState().status == Status::Ok && second.GetState().status == Status::Ok);
    mock::now = 200;
    CHECK(first.Begin()); // Reinitializes only first and retains its previous value.
    CHECK(first.GetState().hasReading);
    update(bus, 1199);
    CHECK(first.GetState().status == Status::Ok);
    update(bus, 1200);
    CHECK(first.GetState().status == Status::Timeout);
    CHECK(first.GetState().hasReading && second.GetState().status == Status::Ok);
    finish(bus);
    CHECK(first.GetState().status == Status::Ok);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 12)};
    const auto missing = device(2).rom;
    TemperatureDS18B20Bus bus(2, nullptr, nullptr, 1);
    TemperatureDS18B20 healthy(bus), absent(bus, missing.data());
    CHECK(bus.Begin());
    CHECK(absent.GetState().status == Status::HardwareError);
    update(bus, 500);
    update(bus, 1000);  // Timeout while a conversion is pending.
    CHECK(healthy.GetState().status == Status::Timeout);
    CHECK(absent.GetState().status == Status::HardwareError);
    finish(bus);
    CHECK(healthy.GetState().status == Status::Ok);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9)};
    TemperatureDS18B20Bus bus(2, nullptr, nullptr, 1);
    TemperatureDS18B20 sensor(bus);
    mock::now = UINT32_MAX - 500;
    CHECK(bus.Begin());
    update(bus, 498);
    CHECK(sensor.GetState().status == Status::NoData);
    update(bus, 499);
    CHECK(sensor.GetState().status == Status::Timeout);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9)};
    physical.cost = 200;
    TemperatureDS18B20Bus bus(2, nullptr, nullptr, 1);
    TemperatureDS18B20 sensor(bus);
    CHECK(bus.Begin());
    CHECK(mock::now >= 1000 && sensor.GetState().status == Status::NoData);
    bus.Update(mock::now);
    CHECK(sensor.GetState().status == Status::Timeout); // Begin time counts.
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9)};
    TemperatureDS18B20Bus bus(2, nullptr, nullptr, 1);
    TemperatureDS18B20 sensor(bus);
    std::vector<Status> statuses;
    CHECK(sensor.OnUpdate(recordStatus, &statuses));
    CHECK(bus.Begin());
    update(bus, 900);
    physical.cost = 40; // Reading crosses the first-reading deadline.
    finish(bus);
    CHECK(statuses.size() == 2 && statuses[0] == Status::Timeout && statuses[1] == Status::Ok);
  }
  reset();
  {
    auto& physical = mock::at(2);
    physical.devices = {device(1, 9), device(2, 9)};
    const auto first_address = physical.devices[0].rom;
    const auto second_address = physical.devices[1].rom;
    TemperatureDS18B20Bus bus(2, nullptr, nullptr, 1);
    TemperatureDS18B20 later(bus, first_address.data());
    TemperatureDS18B20 earlier(bus, second_address.data());
    std::vector<Status> statuses;
    CHECK(later.OnUpdate(recordStatus, &statuses));
    CHECK(earlier.OnUpdate(slowReadingCallback));
    CHECK(bus.Begin());
    update(bus, 900);
    finish(bus);
    CHECK(statuses.size() == 2 && statuses[0] == Status::Timeout && statuses[1] == Status::Ok);
  }
  reset();
  {
    mock::at(2).devices = {device(1, 9)};
    Logger logger;
    TemperatureDS18B20Bus bus(2, &logger, nullptr, UINT32_MAX);
    TemperatureDS18B20 sensor(bus);
    CHECK(logger.has(LogLevel::Warning,
        "First-reading timeout exceeds 4294967 seconds; clamped to the millis clock range"));
    CHECK(bus.Begin());
    const uint32_t maximum_ms = (UINT32_MAX / 1000UL) * 1000UL;
    update(bus, maximum_ms - 1);
    CHECK(sensor.GetState().status == Status::NoData);
    update(bus, maximum_ms);
    CHECK(sensor.GetState().status == Status::Timeout);
  }
  return true;
}

int main() {
  const struct { const char* name; bool (*run)(); } tests[] = {
    {"pasteable eight-byte ROM logs at every severity", pasteableRomLogs},
    {"allocation-aware warning severity and owner changes", allocationAwareDiagnostics},
    {"named allocation owners, aliases and bounded names", namedOwnerDiagnostics},
    {"two explicit sensors share one conversion", twoExplicitSensors},
    {"automatic selection, CRC, family and copied ROM", automaticSelectionAndOwnership},
    {"empty bus, partial failure and automatic recovery", noDeviceAndPartialFailure},
    {"stable identity and targeted initialization", stableIdentityAndTargetedBegin},
    {"topology warnings and conversion inventory snapshot", topologyWarningsAndSnapshot},
    {"shared raw cache, independent calibration and resolution", aliasCalibrationAndResolution},
    {"four resolution wait boundaries", resolutionBoundaries},
    {"independent sensor intervals and aliases", independentSensorIntervals},
    {"application intervals and every registered callback", applicationIntervalsAndCallbacks},
    {"continuous and slower sensor intervals", continuousAndSlowSensor},
    {"sensor becoming due during another conversion", dueDuringConversion},
    {"independent retries after a missing sensor returns", independentRetries},
    {"whole-second sampling and overflow clamp", secondsSamplingInterval},
    {"first reading timeout, recovery and reinitialization", firstReadingTimeout},
    {"post-command clock and rollover", preparationClockAndRollover},
    {"independent buses and duplicate-pin detection", independentBusesAndDuplicatePin},
    {"per-sensor read failure, recovery and presence", readFailureRecoveryAndPresence},
    {"power, capacity and configuration errors", powerCapacityAndConfigurationErrors},
    {"physical temperature validity", physicalValidation},
    {"logger/callback reentry and zero interval", reentryAndZeroInterval},
    {"registration, pending removal and defensive detachment", registrationAndDestruction}
  };
  for (const auto& test : tests) {
    if (!test.run()) return 1;
    std::printf("PASS: %s\n", test.name);
  }
  std::printf("All %u test groups passed (real TemperatureBase, mocked physical buses).\n",
              static_cast<unsigned>(sizeof(tests) / sizeof(tests[0])));
  return 0;
}
