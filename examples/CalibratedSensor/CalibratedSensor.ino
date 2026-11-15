/*
  See BasicUsage for wiring and dependencies.
  The selected ROM is printed once it becomes available. To fix identity,
  uncomment kAddress, replace all eight bytes, and use the commented constructor.
  Calibration is illustrative; replace it with measurements for your sensor.
*/
#include <TemperatureDS18B20.h>

#if defined(ARDUINO_ARCH_ESP32) || defined(ARDUINO_ARCH_ESP8266)
constexpr uint8_t kOneWirePin = 4;
#else
constexpr uint8_t kOneWirePin = 2;
#endif
// const uint8_t kAddress[8] = {0x28, 0xFF, 0x12, 0x34, 0x56, 0x78, 0x90, 0x8A}; // Fake ROM; replace all eight bytes with your sensor's address.

const TemperatureBase::CalibrationPoint kCalibration[] = {
    {0.5f, 0.0f}, {100.5f, 100.0f}
};
TemperatureDS18B20Bus bus(kOneWirePin);  // Default sample interval: 1 second.
TemperatureDS18B20 sensor(bus);
// TemperatureDS18B20 sensor(bus, kAddress); // Use instead of the declaration above.
TemperatureBase& input = sensor;  // Thermostat-compatible polymorphism.
bool configured = false;
bool addressPrinted = false;
uint32_t lastReportMs = 0;

void OnTemperature(const TemperatureBase&, const TemperatureBase::State& state, void*) {
  if (state.status == TemperatureBase::Status::Ok && state.hasReading) {
    Serial.print(F("Calibrated: "));
    Serial.print(state.reading.temperatureC, 2);
    Serial.println(F(" C"));
  } else {
    Serial.print(F("Current status="));
    Serial.println(static_cast<unsigned>(state.status));
    // Any retained reading is historical while status is an error.
  }
}

bool PrintAddress() {
  uint8_t rom[8];
  if (!sensor.GetActiveAddress(rom)) return false;
  Serial.print(F("Selected ROM bytes: "));
  for (uint8_t i = 0; i < 8; ++i) {
    Serial.print(F("0x"));
    if (rom[i] < 16) Serial.print('0');
    Serial.print(rom[i], HEX);
    Serial.print(i == 7 ? '\n' : ',');
  }
  return true;
}

void setup() {
  Serial.begin(115200);
  configured = input.SetCalibration(kCalibration) &&
               input.SetValidInterval(-10.0f, 110.0f) &&
               input.OnUpdate(OnTemperature);
  if (!configured) {
    Serial.println(F("Invalid calibration/range or callback registration failed"));
    return;
  }
  if (!bus.Begin()) Serial.println(F("No ready sensor; the bus will retry automatically"));
  addressPrinted = PrintAddress();
}

void loop() {
  if (!configured) return;
  const uint32_t now = millis();
  bus.Update(now);
  // input.Update(now) can also advance the shared bus through TemperatureBase.
  if (!addressPrinted) addressPrinted = PrintAddress();
  if (static_cast<uint32_t>(now - lastReportMs) >= 3000) {
    lastReportMs = now;
    Serial.print(F("Reading usable (max age 2500 ms): "));
    Serial.println(input.IsUsable(millis(), 2500) ? F("yes") : F("no"));
  }
  delay(1);
}
