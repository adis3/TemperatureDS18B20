#include "TemperatureDS18B20.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr uint32_t kMaxSampleIntervalS = UINT32_MAX / 1000UL;
}

TemperatureDS18B20::TemperatureDS18B20(
    TemperatureDS18B20Bus& bus, const uint8_t* address, ILogger* logger,
    const char* name, uint32_t sample_interval_s)
    : TemperatureDS18B20(bus, address, logger, name, 0, sample_interval_s) {}

TemperatureDS18B20::TemperatureDS18B20(
    TemperatureDS18B20Bus& bus, const uint8_t* address, ILogger* logger,
    const char* name, uint8_t resolution_bits, uint32_t sample_interval_s)
    : TemperatureBase(logger ? logger : bus.logger_, name),
      bus_(&bus), next_(nullptr), has_configured_address_(address != nullptr),
      resolution_bits_(resolution_bits),
      sample_interval_s_(sample_interval_s > kMaxSampleIntervalS ?
                         kMaxSampleIntervalS : sample_interval_s),
      sample_interval_clamped_(sample_interval_s > kMaxSampleIntervalS),
      last_request_ms_(0), started_at_ms_(0), configured_address_{},
      selected_address_{}, effective_resolution_(0), warned_resolution_(0),
      last_fault_(Fault::None), started_(false), has_selected_address_(false),
      ready_(false), request_started_(false), due_(false), cycle_member_(false),
      fresh_reading_(false) {
  if (address) memcpy(configured_address_, address, 8);
  bus.Register(*this);
}

TemperatureDS18B20::~TemperatureDS18B20() {
  if (bus_) bus_->Unregister(*this);
}

void TemperatureDS18B20::ResetBinding(uint32_t started_at_ms) {
  started_ = true;
  started_at_ms_ = started_at_ms;
  fresh_reading_ = false;
  has_selected_address_ = false;
  ready_ = false;
  request_started_ = false;
  due_ = false;
  cycle_member_ = false;
  effective_resolution_ = 0;
  warned_resolution_ = 0;
  last_fault_ = Fault::None;
  if (sample_interval_clamped_)
    Log(LogLevel::Warning, "Sample interval exceeds 4294967 seconds; clamped to the millis clock range");
  memset(selected_address_, 0, sizeof(selected_address_));
  if (resolution_bits_ != 0 && (resolution_bits_ < 9 || resolution_bits_ > 12)) {
    Log(LogLevel::Warning, "Invalid DS18B20 resolution; using 12 bits");
  }
}

uint8_t TemperatureDS18B20::RequestedResolution() const {
  return resolution_bits_ == 0 ? 0 :
      (resolution_bits_ >= 9 && resolution_bits_ <= 12 ? resolution_bits_ : 12);
}

bool TemperatureDS18B20::Begin() {
  if (!bus_) {
    Fail(Status::HardwareError, Fault::DetachedBus, "bus manager no longer exists");
    return false;
  }
  return bus_->BeginSensor(*this);
}

void TemperatureDS18B20::Update(uint32_t now_ms) {
  if (bus_) bus_->Update(now_ms);
  else Fail(Status::HardwareError, Fault::DetachedBus, "bus manager no longer exists");
}

bool TemperatureDS18B20::GetAddress(uint8_t address_out[8]) const {
  if (!bus_ || !has_selected_address_ || !address_out) return false;
  memcpy(address_out, selected_address_, 8);
  return true;
}

const uint8_t* TemperatureDS18B20::GetAddress() const {
  return bus_ && has_selected_address_ ? selected_address_ : nullptr;
}

uint16_t TemperatureDS18B20::GetDeviceCount() const {
  return bus_ ? bus_->GetDeviceCount() : 0;
}

uint16_t TemperatureDS18B20::GetConversionWaitMs() const {
  return bus_ ? bus_->GetConversionWaitMs() : 0;
}

bool TemperatureDS18B20::IsConversionPending() const {
  return bus_ && bus_->IsConversionPending();
}

void TemperatureDS18B20::SetBusDiagnostics(bool enabled) {
  if (bus_) bus_->SetBusDiagnostics(enabled);
}

void TemperatureDS18B20::Fail(Status status, Fault fault, const char* reason) {
  if (last_fault_ != fault || GetState().status != status) {
    char address[TemperatureDS18B20Bus::kAddressTextSize];
    char message[170];
    TemperatureDS18B20Bus::FormatAddress(
        has_selected_address_ ? selected_address_ :
        (has_configured_address_ ? configured_address_ : nullptr),
        address, sizeof(address));
    snprintf(message, sizeof(message), "DS18B20 pin=%u ROM=%s: %s",
             static_cast<unsigned>(bus_ ? bus_->GetPin() : 255), address, reason);
    last_fault_ = fault;
    Log(LogLevel::Error, message);
  }
  ReportError(status);
}

bool TemperatureDS18B20::AcceptTemperature(float temperature, uint32_t sampled_at_ms) {
  if (temperature == DEVICE_DISCONNECTED_C) {
    ready_ = false;
    Fail(Status::Disconnected, Fault::ReadFailed, "read disconnected or scratchpad CRC failed");
  } else if (!isfinite(temperature) || temperature < -55.0f || temperature > 125.0f) {
    Fail(Status::InvalidReading, Fault::InvalidTemperature, "non-finite, device error, or outside -55..125 C");
  } else {
    const Status previous = GetState().status;
    if (PublishTemperature(temperature, sampled_at_ms)) {
      fresh_reading_ = true;
      if (previous != Status::Ok && previous != Status::NoData)
        Log(LogLevel::Info, "DS18B20 recovered; fresh reading accepted");
      last_fault_ = Fault::None;
      return true;
    }
    Fail(GetState().status, Fault::ValidationRejected, "base calibration/valid interval rejected reading");
  }
  return false;
}
