/*
  Same three-wire wiring as BasicUsage; Serial Monitor at 115200 baud.
  Uses the companion SerialLogger implementation of ILogger.
  Inventory labels each physical ROM Allocated/Unallocated and counts its objects.
  If any ROM is unallocated, all physical inventory/raw rows use Warning;
  otherwise they use Debug. Inventory repeats on topology/allocation changes;
  enabled raw diagnostics repeat at each conversion. Allocated raw rows name
  their sensor object (allocation=allocated to 'Room'); aliases get one row each.
  Unplug/reconnect a configured sensor to see Error/Info recovery messages.
  ROMs in logs are eight-byte C++ initializers: copy the braces and their
  contents into the kAddress declaration below to configure a sensor.
*/
#include <SerialLogger.h>
#include <TemperatureDS18B20.h>

#if defined(ARDUINO_ARCH_ESP32) || defined(ARDUINO_ARCH_ESP8266)
constexpr uint8_t kOneWirePin = 4;
#else
constexpr uint8_t kOneWirePin = 2;
#endif
// const uint8_t kAddress[8] = {0x28, 0xFF, 0x12, 0x34, 0x56, 0x78, 0x90, 0x8A}; // Fake ROM; replace all eight bytes with your sensor's address.

TemperatureDS18B20Bus* bus = nullptr;

void setup() {
  Serial.begin(115200);
  // Construct after Serial begins: TemperatureBase construction also logs.
  static SerialLogger logger(Serial, LogLevel::Debug);
  // The final manager argument is the sample interval in seconds.
  static TemperatureDS18B20Bus sharedBus(kOneWirePin, &logger, "Room bus", 1);
  // Inherits the bus logger; requests 9-bit resolution for its selected ROM.
  static TemperatureDS18B20 sensor(sharedBus, nullptr, nullptr, "Room", 9);
  // static TemperatureDS18B20 sensor(sharedBus, kAddress, nullptr, "Room", 9); // Use instead of the declaration above.
  bus = &sharedBus;
  bus->SetBusDiagnostics(true);  // false suppresses raw readings; inventory warnings remain.
  if (!bus->Begin()) Serial.println(F("No ready sensor; the bus will retry automatically"));
}

void loop() {
  bus->Update(millis());  // One shared conversion and publication to all sensors.
  delay(1);
}
