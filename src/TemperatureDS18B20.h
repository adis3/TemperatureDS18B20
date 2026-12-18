#ifndef TEMPERATURE_DS18B20_H
#define TEMPERATURE_DS18B20_H

#include <TemperatureBase.h>
#include "TemperatureDS18B20Bus.h"

// Logical sensor, borrowing a shared bus. Construct the bus first and keep
// it alive until all sensors are destroyed. Never destroy during callbacks.
class TemperatureDS18B20 final : public TemperatureBase {
 public:
  // Address is copied. Null selects the lowest readable valid DS18B20 ROM.
  // Null logger inherits the bus logger. Name/calibration tables are borrowed.
  // Sampling interval is in whole seconds: default 1; zero is continuous.
  // Values above 4294967 seconds are clamped with a warning at Begin.
  explicit TemperatureDS18B20(TemperatureDS18B20Bus& bus,
                             const uint8_t* address = nullptr,
                             ILogger* logger = nullptr,
                             const char* name = nullptr,
                             uint32_t sample_interval_s = 1);

  // To specify resolution as well, pass both resolution and interval.
  // Resolution: 0 preserves hardware; 9..12 requests volatile configuration.
  TemperatureDS18B20(TemperatureDS18B20Bus& bus, const uint8_t* address,
                     ILogger* logger, const char* name, uint8_t resolution_bits,
                     uint32_t sample_interval_s);
  ~TemperatureDS18B20() override;

  // Initializes this sensor, or all registered sensors on first bus use.
  bool Begin() override;
  // Advances the shared bus, including all its other initialized sensors.
  void Update(uint32_t now_ms) override;

  bool GetAddress(uint8_t address_out[8]) const;
  const uint8_t* GetAddress() const;
  bool GetActiveAddress(uint8_t address_out[8]) const {
    return GetAddress(address_out);
  }
  bool IsReady() const { return bus_ && ready_; }
  uint8_t GetEffectiveResolution() const { return effective_resolution_; }
  uint16_t GetDeviceCount() const;
  uint16_t GetConversionWaitMs() const;
  bool IsConversionPending() const;
  void SetBusDiagnostics(bool enabled);

 private:
  friend class TemperatureDS18B20Bus;
  enum class Fault : uint8_t {
    None, InvalidAddress, MissingSelected, Resolution, ReadFailed,
    InvalidTemperature, ValidationRejected, BusFault, DetachedBus
  };
  void ResetBinding(uint32_t started_at_ms);
  uint8_t RequestedResolution() const;
  bool AcceptTemperature(float temperature, uint32_t sampled_at_ms);
  void Fail(Status status, Fault fault, const char* reason);

  TemperatureDS18B20Bus* bus_;
  TemperatureDS18B20* next_;
  const bool has_configured_address_;
  const uint8_t resolution_bits_;
  const uint32_t sample_interval_s_;
  const bool sample_interval_clamped_;
  uint32_t last_request_ms_;
  uint32_t started_at_ms_;
  uint8_t configured_address_[8];
  uint8_t selected_address_[8];
  uint8_t effective_resolution_;
  uint8_t warned_resolution_;
  Fault last_fault_;
  bool started_;
  bool has_selected_address_;
  bool ready_;
  bool request_started_;
  bool due_;
  bool cycle_member_;
  bool fresh_reading_;
};

#endif  // TEMPERATURE_DS18B20_H
