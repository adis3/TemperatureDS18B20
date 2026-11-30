/*
  Externally powered DS18B20: GND -> GND, VDD -> board supply,
  DQ -> kOneWirePin, 4.7 kOhm pull-up from DQ to VDD.
  ESP8266/ESP32: use 3.3 V supply/logic. Check the sensor pinout.
  One manager owns each physical bus. Sensor addresses are optional.
  Install TemperatureBase, ILogger, OneWire and DallasTemperature.
  Open Serial Monitor at 115200 baud.
*/
#include <TemperatureDS18B20.h>

#if defined(ARDUINO_ARCH_ESP32) || defined(ARDUINO_ARCH_ESP8266)
constexpr uint8_t kOneWirePin = 4;
#else
constexpr uint8_t kOneWirePin = 2;  // Arduino Mega
#endif
// const uint8_t kAddress[8] = {0x28, 0xFF, 0x12, 0x34, 0x56, 0x78, 0x90, 0x8A}; // Fake ROM; replace all eight bytes with your sensor's address.

TemperatureDS18B20Bus bus(kOneWirePin);
TemperatureDS18B20 sensor(bus);  // Default sample interval: 1 second.
// TemperatureDS18B20 sensor(bus, kAddress); // Use instead of the declaration above.
bool subscribed = false;

void PrintReading(const TemperatureBase&, const TemperatureBase::State& state, void*) {
  if (state.status == TemperatureBase::Status::Ok && state.hasReading) {
    Serial.print(state.reading.temperatureC, 2);
    Serial.println(F(" C"));
  } else {
    Serial.print(F("Sensor error, status="));
    Serial.println(static_cast<unsigned>(state.status));
  }
}

void setup() {
  Serial.begin(115200);
  subscribed = sensor.OnUpdate(PrintReading);
  if (!subscribed) {
    Serial.println(F("Callback registration failed"));
    return;
  }
  if (!bus.Begin()) Serial.println(F("No ready sensor; the bus will retry automatically"));
}

void loop() {
  if (!subscribed) return;
  bus.Update(millis());  // One call services every sensor registered on this bus.
  delay(1);             // Allows ESP background tasks to run.
}
