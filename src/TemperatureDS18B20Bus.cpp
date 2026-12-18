#include "TemperatureDS18B20Bus.h"
#include "TemperatureDS18B20.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr uint32_t kMaxFirstReadingTimeoutS = UINT32_MAX / 1000UL;

class BusyGuard {
 public:
  explicit BusyGuard(bool& busy) : busy_(busy) { busy_ = true; }
  ~BusyGuard() { busy_ = false; }
 private:
  bool& busy_;
};
}

constexpr uint8_t TemperatureDS18B20Bus::kMaxDevices;
constexpr size_t TemperatureDS18B20Bus::kAddressTextSize;
TemperatureDS18B20Bus* TemperatureDS18B20Bus::instances_ = nullptr;

TemperatureDS18B20Bus::TemperatureDS18B20Bus(
    uint8_t pin, ILogger* logger, const char* name, uint32_t first_reading_timeout_s)
    : pin_(pin), logger_(logger), name_(name),
      first_reading_timeout_s_(first_reading_timeout_s > kMaxFirstReadingTimeoutS ?
                               kMaxFirstReadingTimeoutS : first_reading_timeout_s),
      wire_(pin), driver_(&wire_),
      sensors_(nullptr), next_instance_(instances_), devices_{},
      device_count_(0), tracked_count_(0), conversion_wait_ms_(0),
      conversion_started_ms_(0), last_update_ms_(0),
      last_fault_(Fault::None), initialized_(false),
      conversion_pending_(false),
      has_update_time_(false), busy_(false), diagnostics_(true),
      inventory_dirty_(true), topology_changed_(false) {
  instances_ = this;
  if (first_reading_timeout_s > kMaxFirstReadingTimeoutS)
    Log(LogLevel::Warning, "First-reading timeout exceeds 4294967 seconds; clamped to the millis clock range");
}

TemperatureDS18B20Bus::~TemperatureDS18B20Bus() {
  // Detach defensively; the supported lifetime order is sensors before bus.
  while (sensors_) {
    TemperatureDS18B20* sensor = sensors_;
    sensors_ = sensor->next_;
    sensor->bus_ = nullptr;
    sensor->next_ = nullptr;
    sensor->ready_ = false;
    sensor->cycle_member_ = false;
  }
  TemperatureDS18B20Bus** link = &instances_;
  while (*link && *link != this) link = &(*link)->next_instance_;
  if (*link) *link = next_instance_;
}

void TemperatureDS18B20Bus::Register(TemperatureDS18B20& sensor) {
  sensor.next_ = sensors_;
  sensors_ = &sensor;
  inventory_dirty_ = true;
}

void TemperatureDS18B20Bus::Unregister(TemperatureDS18B20& sensor) {
  TemperatureDS18B20** link = &sensors_;
  while (*link && *link != &sensor) link = &(*link)->next_;
  if (*link) *link = sensor.next_;
  sensor.bus_ = nullptr;
  sensor.next_ = nullptr;
  inventory_dirty_ = true;
}

uint16_t TemperatureDS18B20Bus::GetSensorCount() const {
  uint16_t count = 0;
  for (const TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_)
    if (count != UINT16_MAX) ++count;
  return count;
}

bool TemperatureDS18B20Bus::HasUniquePin() const {
  for (const TemperatureDS18B20Bus* bus = instances_; bus; bus = bus->next_instance_)
    if (bus != this && bus->pin_ == pin_) return false;
  return true;
}

void TemperatureDS18B20Bus::Log(LogLevel level, const char* message) const {
  if (!logger_) return;
  char source[90];
  snprintf(source, sizeof(source), "DS18B20Bus '%.48s' pin=%u",
           name_ && name_[0] ? name_ : "unnamed", static_cast<unsigned>(pin_));
  logger_->Log(level, source, message);
}

bool TemperatureDS18B20Bus::IsAddressValid(const uint8_t* address) {
  return address && address[0] == 0x28 && OneWire::crc8(address, 7) == address[7];
}

uint16_t TemperatureDS18B20Bus::ConversionTimeMs(uint8_t resolution) {
  switch (resolution) {
    case 9: return 96;
    case 10: return 190;
    case 11: return 377;
    default: return 752;
  }
}

void TemperatureDS18B20Bus::FormatAddress(const uint8_t* address, char* text, size_t size) {
  if (!address) {
    snprintf(text, size, "unselected");
    return;
  }
  snprintf(text, size, "{0x%02X, 0x%02X, 0x%02X, 0x%02X, "
                       "0x%02X, 0x%02X, 0x%02X, 0x%02X}",
           static_cast<unsigned>(address[0]), static_cast<unsigned>(address[1]),
           static_cast<unsigned>(address[2]), static_cast<unsigned>(address[3]),
           static_cast<unsigned>(address[4]), static_cast<unsigned>(address[5]),
           static_cast<unsigned>(address[6]), static_cast<unsigned>(address[7]));
}

void TemperatureDS18B20Bus::FormatTemperature(float value, char* text, size_t size) {
  if (!isfinite(value) || value < -55.0f || value > 125.0f) {
    snprintf(text, size, "unavailable");
    return;
  }
  const long scaled = lroundf(value * 100.0f);
  const unsigned long magnitude = static_cast<unsigned long>(scaled < 0 ? -scaled : scaled);
  snprintf(text, size, "%s%lu.%02lu", scaled < 0 ? "-" : "", magnitude / 100, magnitude % 100);
}

void TemperatureDS18B20Bus::Fail(Fault fault, const char* reason) {
  if (last_fault_ != fault) {
    last_fault_ = fault;
    Log(LogLevel::Error, reason);
  }
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
    if (!sensor->started_) continue;
    sensor->ready_ = false;
    sensor->cycle_member_ = false;
    const TemperatureBase::Status status =
        fault == Fault::NoDevice && sensor->has_selected_address_ ?
        TemperatureBase::Status::Disconnected : TemperatureBase::Status::HardwareError;
    sensor->Fail(status, TemperatureDS18B20::Fault::BusFault, reason);
  }
}

void TemperatureDS18B20Bus::Scan() {
  uint8_t previous[kMaxDevices][8];
  const uint8_t previous_count = tracked_count_;
  const uint16_t previous_total = device_count_;
  for (uint8_t i = 0; i < previous_count; ++i) memcpy(previous[i], devices_[i].address, 8);
  device_count_ = 0;
  tracked_count_ = 0;
  wire_.reset_search();
  uint8_t address[8];
  while (wire_.search(address)) {
    if (!IsAddressValid(address)) continue;
    if (device_count_ != UINT16_MAX) ++device_count_;
    if (tracked_count_ == kMaxDevices) continue;
    Device& device = devices_[tracked_count_++];
    memcpy(device.address, address, 8);
    device.temperature = NAN;
    device.resolution = driver_.getResolution(address);
    device.readable = device.resolution >= 9 && device.resolution <= 12;
    device.parasite = driver_.readPowerSupply(address);
    device.read = false;
  }
  wire_.reset_search();
  // Sort the complete bounded inventory so enumeration order cannot look
  // like a topology change and same-count device replacements are detected.
  for (uint8_t i = 1; i < tracked_count_; ++i) {
    uint8_t j = i;
    while (j > 0 && memcmp(devices_[j].address, devices_[j - 1].address, 8) < 0) {
      const Device swap = devices_[j];
      devices_[j] = devices_[j - 1];
      devices_[j - 1] = swap;
      --j;
    }
  }
  topology_changed_ = previous_count != tracked_count_ || previous_total != device_count_;
  for (uint8_t i = 0; !topology_changed_ && i < tracked_count_; ++i)
    if (memcmp(previous[i], devices_[i].address, 8) != 0) topology_changed_ = true;
}

int TemperatureDS18B20Bus::FindDevice(const uint8_t* address) const {
  for (uint8_t i = 0; i < tracked_count_; ++i)
    if (memcmp(devices_[i].address, address, 8) == 0) return i;
  return -1;
}

bool TemperatureDS18B20Bus::IsAllocatedTo(
    const TemperatureDS18B20& sensor, const uint8_t* address) {
  // An explicit address reserves the ROM even before a successful binding.
  // Automatic objects allocate only their selected ROM, retaining its identity.
  const uint8_t* assigned = sensor.has_selected_address_ ? sensor.selected_address_ :
      (sensor.has_configured_address_ ? sensor.configured_address_ : nullptr);
  return assigned && memcmp(assigned, address, 8) == 0;
}

uint16_t TemperatureDS18B20Bus::GetAllocationCount(const uint8_t* address) const {
  uint16_t count = 0;
  for (const TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_)
    if (IsAllocatedTo(*sensor, address) && count != UINT16_MAX) ++count;
  return count;
}

uint8_t TemperatureDS18B20Bus::GetAllocatedDeviceCount() const {
  uint8_t count = 0;
  for (uint8_t i = 0; i < tracked_count_; ++i)
    if (GetAllocationCount(devices_[i].address)) ++count;
  return count;
}

void TemperatureDS18B20Bus::BindSensors() {
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
    sensor->cycle_member_ = false;
    if (!sensor->started_) continue;
    sensor->ready_ = false;
    sensor->effective_resolution_ = 0;
    if (sensor->has_configured_address_ && !IsAddressValid(sensor->configured_address_)) {
      sensor->Fail(TemperatureBase::Status::HardwareError,
                   TemperatureDS18B20::Fault::InvalidAddress, "invalid DS18B20 family/ROM CRC");
      continue;
    }
    if (!sensor->has_selected_address_) {
      int selected = -1;
      if (sensor->has_configured_address_) {
        selected = FindDevice(sensor->configured_address_);
      } else {
        for (uint8_t i = 0; i < tracked_count_; ++i)
          if (devices_[i].readable) { selected = i; break; }
      }
      if (selected >= 0 && devices_[selected].readable) {
        memcpy(sensor->selected_address_, devices_[selected].address, 8);
        sensor->has_selected_address_ = true;
        inventory_dirty_ = true;
        char rom[kAddressTextSize];
        char message[70];
        FormatAddress(sensor->selected_address_, rom, sizeof(rom));
        snprintf(message, sizeof(message), "DS18B20 bound ROM=%s", rom);
        sensor->Log(LogLevel::Info, message);
      }
    }
    const int index = sensor->has_selected_address_ ? FindDevice(sensor->selected_address_) : -1;
    if (index < 0 || !devices_[index].readable) {
      sensor->Fail(sensor->has_selected_address_ ? TemperatureBase::Status::Disconnected :
                   TemperatureBase::Status::HardwareError,
                   TemperatureDS18B20::Fault::MissingSelected,
                   "selected/configured sensor missing or scratchpad unreadable");
      continue;
    }
    sensor->ready_ = true;
    sensor->effective_resolution_ = devices_[index].resolution;
  }
}

void TemperatureDS18B20Bus::ConfigureResolutions() {
  for (uint8_t i = 0; i < tracked_count_; ++i) {
    Device& device = devices_[i];
    if (!device.readable) continue;
    uint8_t requested = 0;
    for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
      if (sensor->started_ && sensor->has_selected_address_ &&
          memcmp(sensor->selected_address_, device.address, 8) == 0 &&
          sensor->RequestedResolution() > requested)
        requested = sensor->RequestedResolution();
    }
    bool configured = true;
    if (requested && requested != device.resolution) {
      configured = driver_.setResolution(device.address, requested);
      device.resolution = driver_.getResolution(device.address);
      configured = configured && device.resolution == requested;
    }
    for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
      if (!sensor->started_ || !sensor->has_selected_address_ ||
          memcmp(sensor->selected_address_, device.address, 8) != 0) continue;
      if (!configured) {
        sensor->ready_ = false;
        sensor->Fail(TemperatureBase::Status::HardwareError,
                     TemperatureDS18B20::Fault::Resolution, "resolution write/readback failed");
        continue;
      }
      sensor->effective_resolution_ = device.resolution;
      const uint8_t own_request = sensor->RequestedResolution();
      if (own_request && own_request < requested) {
        if (sensor->warned_resolution_ != requested) {
          sensor->warned_resolution_ = requested;
          sensor->Log(LogLevel::Warning, "Shared ROM uses the highest resolution requested by its sensor objects");
        }
      } else sensor->warned_resolution_ = 0;
    }
  }
}

void TemperatureDS18B20Bus::ReportInventory() {
  if (!inventory_dirty_ && !topology_changed_) return;
  inventory_dirty_ = false;
  topology_changed_ = false;
  const uint8_t allocated = GetAllocatedDeviceCount();
  // An overflow also requires Warning: allocation beyond the bounded inventory
  // is unknown, so the summary explicitly labels allocation counts as tracked.
  const bool allocation_warning = allocated < device_count_;
  char message[120];
  snprintf(message, sizeof(message),
           "%u physical DS18B20(s), %u sensor object(s); tracked: %u allocated, %u unallocated",
           static_cast<unsigned>(device_count_), static_cast<unsigned>(GetSensorCount()),
           static_cast<unsigned>(allocated), static_cast<unsigned>(tracked_count_ - allocated));
  Log(allocation_warning ? LogLevel::Warning : LogLevel::Info, message);
  for (uint8_t i = 0; i < tracked_count_; ++i) {
    const uint16_t owners = GetAllocationCount(devices_[i].address);
    char rom[kAddressTextSize];
    FormatAddress(devices_[i].address, rom, sizeof(rom));
    snprintf(message, sizeof(message), "%s DS18B20 ROM=%s sensor objects=%u",
             owners ? "Allocated" : "Unallocated", rom, static_cast<unsigned>(owners));
    Log(allocation_warning ? LogLevel::Warning : LogLevel::Debug, message);
  }
  if (device_count_ > 1) {
    for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
      if (!sensor->started_ || sensor->has_configured_address_ || !sensor->has_selected_address_) continue;
      char rom[kAddressTextSize];
      FormatAddress(sensor->selected_address_, rom, sizeof(rom));
      snprintf(message, sizeof(message), "Automatic selection ambiguous: %u ROMs; using ROM=%s",
               static_cast<unsigned>(device_count_), rom);
      sensor->Log(LogLevel::Warning, message);
    }
  }
}

bool TemperatureDS18B20Bus::Prepare() {
  if (!HasUniquePin()) {
    Fail(Fault::DuplicatePin, "More than one bus manager uses this data pin");
    return false;
  }
  Scan();
  if (device_count_ > kMaxDevices) {
    ReportInventory();
    Fail(Fault::InventoryFull, "Bus inventory exceeds 16 DS18B20 ROMs; conversion blocked");
    return false;
  }
  if (!device_count_) {
    ReportInventory();
    Fail(Fault::NoDevice, "No DS18B20 responds on the bus");
    return false;
  }
  for (uint8_t i = 0; i < tracked_count_; ++i) {
    if (devices_[i].parasite) {
      ReportInventory();
      Fail(Fault::ParasitePower, "Parasite power unsupported; use VDD on every DS18B20");
      return false;
    }
  }
  BindSensors();
  ConfigureResolutions();
  uint8_t slowest = 9;
  for (uint8_t i = 0; i < tracked_count_; ++i) {
    const uint8_t resolution = devices_[i].resolution;
    if (resolution < 9 || resolution > 12) slowest = 12;
    else if (resolution > slowest) slowest = resolution;
  }
  conversion_wait_ms_ = ConversionTimeMs(slowest);
  ReportInventory();
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_)
    if (sensor->started_ && sensor->ready_) return true;
  return false;
}

bool TemperatureDS18B20Bus::Initialize(TemperatureDS18B20* target) {
  if (busy_ || conversion_pending_) return false;
  BusyGuard guard(busy_);
  const uint32_t started_at_ms = millis();
  const bool initialize_all = !initialized_ || !target;
  if (initialize_all) {
    has_update_time_ = false;
    conversion_wait_ms_ = 0;
    last_fault_ = Fault::None;
  }
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_)
    if (initialize_all || sensor == target) sensor->ResetBinding(started_at_ms);
  inventory_dirty_ = true;
  if (!HasUniquePin()) {
    Fail(Fault::DuplicatePin, "More than one bus manager uses this data pin");
    return false;
  }
  if (!initialized_) {
    driver_.setAutoSaveScratchPad(false);
    driver_.begin();
    driver_.setWaitForConversion(false);
    initialized_ = true;
  }
  const bool any_ready = Prepare();
  if (any_ready) Log(LogLevel::Info, "Shared DS18B20 bus ready");
  return target ? target->ready_ : any_ready;
}

bool TemperatureDS18B20Bus::Begin() { return Initialize(nullptr); }

bool TemperatureDS18B20Bus::BeginSensor(TemperatureDS18B20& sensor) {
  return Initialize(&sensor);
}

void TemperatureDS18B20Bus::CheckFirstReadingTimeouts() {
  if (!first_reading_timeout_s_) return;
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
    if (!sensor->started_ || sensor->fresh_reading_ ||
        static_cast<uint32_t>(millis() - sensor->started_at_ms_) <
            first_reading_timeout_s_ * 1000UL)
      continue;
    const TemperatureBase::Status status = sensor->GetState().status;
    // Ok may refer to a historical reading retained across Begin().
    if (status == TemperatureBase::Status::NoData || status == TemperatureBase::Status::Ok)
      sensor->ReportError(TemperatureBase::Status::Timeout);
  }
}

void TemperatureDS18B20Bus::CompleteConversion() {
  bool any_valid_read = false;
  const LogLevel raw_level = GetAllocatedDeviceCount() < device_count_ ?
      LogLevel::Warning : LogLevel::Debug;
  // Read every required physical ROM before invoking application callbacks.
  // This is the pre-command inventory: newly attached devices are not read.
  for (uint8_t i = 0; i < tracked_count_; ++i) {
    Device& device = devices_[i];
    bool needed = diagnostics_;
    for (TemperatureDS18B20* sensor = sensors_; sensor && !needed; sensor = sensor->next_)
      if (sensor->cycle_member_ &&
          memcmp(sensor->selected_address_, device.address, 8) == 0) needed = true;
    if (!needed) continue;
    device.temperature = driver_.getTempC(device.address);
    device.read = true;
    if (isfinite(device.temperature) && device.temperature >= -55 && device.temperature <= 125)
      any_valid_read = true;
    if (diagnostics_) {
      char rom[kAddressTextSize], value[24], message[192];
      FormatAddress(device.address, rom, sizeof(rom));
      FormatTemperature(device.temperature, value, sizeof(value));
      bool allocated = false;
      // One row per owner handles any number of aliases with bounded storage.
      // The physical reading above is reused for every named diagnostic row.
      for (const TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
        if (!IsAllocatedTo(*sensor, device.address)) continue;
        allocated = true;
        const char* name = sensor->GetName();
        snprintf(message, sizeof(message),
                 "ROM=%s allocation=allocated to '%.50s%s' raw temperature=%s C",
                 rom, name, strlen(name) > 50 ? "..." : "", value);
        Log(raw_level, message);
      }
      if (!allocated) {
        snprintf(message, sizeof(message), "ROM=%s allocation=unallocated raw temperature=%s C",
                 rom, value);
        Log(raw_level, message);
      }
    }
  }
  CheckFirstReadingTimeouts();
  const uint32_t sampled_at = millis();
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
    if (!sensor->cycle_member_) continue;
    // Earlier sensor callbacks can take long enough to cross another deadline.
    CheckFirstReadingTimeouts();
    sensor->cycle_member_ = false;
    const int index = FindDevice(sensor->selected_address_);
    if (index >= 0 && devices_[index].read)
      sensor->AcceptTemperature(devices_[index].temperature, sampled_at);
  }
  if (any_valid_read && last_fault_ != Fault::None) {
    last_fault_ = Fault::None;
    Log(LogLevel::Info, "DS18B20 bus communication recovered");
  }
}

void TemperatureDS18B20Bus::Update(uint32_t now_ms) {
  if (!initialized_ || busy_) return;
  // Calling Update through several sensors at the same loop timestamp
  // services the bus once, even for a zero sampling interval.
  if (has_update_time_ && last_update_ms_ == now_ms) return;
  BusyGuard guard(busy_);
  has_update_time_ = true;
  last_update_ms_ = now_ms;
  CheckFirstReadingTimeouts();
  if (conversion_pending_) {
    if (static_cast<uint32_t>(millis() - conversion_started_ms_) < conversion_wait_ms_) return;
    conversion_pending_ = false;
    CompleteConversion();
    return;
  }
  bool any_due = false;
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_) {
    sensor->due_ = sensor->started_ &&
        (!sensor->request_started_ ||
         static_cast<uint32_t>(now_ms - sensor->last_request_ms_) >=
             sensor->sample_interval_s_ * 1000UL);
    if (!sensor->due_) continue;
    sensor->request_started_ = true;
    sensor->last_request_ms_ = now_ms;
    any_due = true;
  }
  if (!any_due) return;
  const bool prepared = Prepare();
  CheckFirstReadingTimeouts();
  if (!prepared) return;
  bool any_ready_due = false;
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_)
    if (sensor->due_ && sensor->ready_) any_ready_due = true;
  if (!any_ready_due) return;
  if (!wire_.reset()) {
    Fail(Fault::BusReset, "No presence pulse before conversion");
    return;
  }
  wire_.skip();
  wire_.write(0x44, 0);  // External power only.
  conversion_started_ms_ = millis();
  conversion_pending_ = true;
  for (TemperatureDS18B20* sensor = sensors_; sensor; sensor = sensor->next_)
    sensor->cycle_member_ = sensor->due_ && sensor->ready_;
  Log(LogLevel::Debug, "Shared broadcast conversion started");
}
