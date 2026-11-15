#ifndef TEMPERATURE_DS18B20_BUS_H
#define TEMPERATURE_DS18B20_BUS_H

#include <Arduino.h>
#include <DallasTemperature.h>
#include <ILogger.h>
#include <OneWire.h>

class TemperatureDS18B20;

// One manager per physical data pin. All sensors on that pin borrow this
// manager. Call from one loop/task; there are no cross-task locks.
class TemperatureDS18B20Bus final {
 public:
  static constexpr uint8_t kMaxDevices = 16;

  // Sampling interval is in whole seconds: default 1; zero is continuous.
  // Values above 4294967 seconds are clamped with a warning at Begin.
  explicit TemperatureDS18B20Bus(uint8_t pin, ILogger* logger = nullptr,
                                const char* name = nullptr,
                                uint32_t sample_interval_s = 1);
  ~TemperatureDS18B20Bus();
  TemperatureDS18B20Bus(const TemperatureDS18B20Bus&) = delete;
  TemperatureDS18B20Bus& operator=(const TemperatureDS18B20Bus&) = delete;
  TemperatureDS18B20Bus(TemperatureDS18B20Bus&&) = delete;
  TemperatureDS18B20Bus& operator=(TemperatureDS18B20Bus&&) = delete;

  // Initialize all registered sensors. True if at least one is ready.
  // Update retries even after false. Reentrant/pending Begin is rejected.
  bool Begin();
  void Update(uint32_t now_ms);

  uint8_t GetPin() const { return pin_; }
  uint16_t GetDeviceCount() const { return device_count_; }
  uint16_t GetSensorCount() const;
  uint16_t GetConversionWaitMs() const { return conversion_wait_ms_; }
  bool IsConversionPending() const { return conversion_pending_; }
  // Raw readings are Warning while any physical ROM is unallocated; otherwise Debug.
  void SetBusDiagnostics(bool enabled) { diagnostics_ = enabled; }

 private:
  friend class TemperatureDS18B20;
  struct Device {
    uint8_t address[8];
    float temperature;
    uint8_t resolution;
    bool readable;
    bool parasite;
    bool read;
  };
  enum class Fault : uint8_t {
    None, NoDevice, ParasitePower, InventoryFull, DuplicatePin, BusReset
  };

  // Eight 0xXX bytes, seven comma-space separators, braces and terminator.
  static constexpr size_t kAddressTextSize = 49;
  static TemperatureDS18B20Bus* instances_;
  static bool IsAddressValid(const uint8_t* address);
  static uint16_t ConversionTimeMs(uint8_t resolution);
  static void FormatAddress(const uint8_t* address, char* text, size_t size);
  static void FormatTemperature(float value, char* text, size_t size);

  void Register(TemperatureDS18B20& sensor);
  void Unregister(TemperatureDS18B20& sensor);
  bool Initialize(TemperatureDS18B20* target);
  bool BeginSensor(TemperatureDS18B20& sensor);
  bool HasUniquePin() const;
  void Scan();
  int FindDevice(const uint8_t* address) const;
  static bool IsAllocatedTo(const TemperatureDS18B20& sensor, const uint8_t* address);
  uint16_t GetAllocationCount(const uint8_t* address) const;
  uint8_t GetAllocatedDeviceCount() const;
  bool Prepare();
  void BindSensors();
  void ConfigureResolutions();
  void ReportInventory();
  void CompleteConversion();
  void Fail(Fault fault, const char* reason);
  void Log(LogLevel level, const char* message) const;

  const uint8_t pin_;
  ILogger* logger_;
  const char* name_;
  const uint32_t sample_interval_s_;
  const bool sample_interval_clamped_;
  OneWire wire_;
  DallasTemperature driver_;
  TemperatureDS18B20* sensors_;
  TemperatureDS18B20Bus* next_instance_;
  Device devices_[kMaxDevices];
  uint16_t device_count_;
  uint8_t tracked_count_;
  uint16_t conversion_wait_ms_;
  uint32_t last_request_ms_;
  uint32_t conversion_started_ms_;
  uint32_t last_update_ms_;
  Fault last_fault_;
  bool initialized_;
  bool conversion_pending_;
  bool request_started_;
  bool has_update_time_;
  bool busy_;
  bool diagnostics_;
  bool inventory_dirty_;
  bool topology_changed_;
};

#endif  // TEMPERATURE_DS18B20_BUS_H
