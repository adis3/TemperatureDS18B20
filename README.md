# TemperatureDS18B20

Arduino DS18B20 sensors with one shared manager per physical 1-Wire bus.
Version **3.0.0** combines the original drivers' functionality while coordinating
multiple addressed sensors safely. Each sensor remains a TemperatureBase.

## Install and wire

Install this folder in your sketchbook's libraries directory with these dependencies:

| Dependency | Minimum version |
| --- | --- |
| TemperatureBase | 1.0.0 |
| ILogger | 1.0.0 |
| SerialLogger (used by LoggingAndDiagnostics) | 1.0.0 |
| OneWire | 2.3.8 |
| DallasTemperature | 4.0.6 |

Use externally powered three-wire sensors: GND to GND, VDD to the appropriate
supply, DQ to the manager's pin, with a typical 4.7 kOhm pull-up from DQ to VDD.
For ESP8266/ESP32, use 3.3 V supply/logic. Verify the actual sensor pinout.
All sensors on a bus must be externally powered; any detected parasite-powered
DS18B20 blocks conversions on that bus.

Declared architectures are AVR, ESP8266 and ESP32. Build validation targets are
Arduino Mega 2560 and ESP32 Dev Module; see tests/VALIDATION.md for actual results.
Smaller AVR boards and ESP8266 have not been validated.

## Construction and address selection

```cpp
#include <TemperatureDS18B20.h>

// Pin and optional logger/name (default first-reading timeout: 5 seconds):
TemperatureDS18B20Bus bus(4, nullptr, "Heating bus");

// Automatic: selects the lowest readable valid DS18B20 ROM on this bus:
TemperatureDS18B20 room(bus);

// Explicit: replace this fake ROM with all eight actual bytes, including CRC:
const uint8_t boilerAddress[8] = {0x28, 0xFF, 0x12, 0x34, 0x56, 0x78, 0x90, 0x8A};
TemperatureDS18B20 boiler(bus, boilerAddress);
```

For two specific physical sensors, pass a distinct actual ROM to each object:

```cpp
TemperatureDS18B20 first(bus, firstAddress, nullptr, "Room", 5);
TemperatureDS18B20 second(bus, secondAddress, nullptr, "Boiler", 30);
```

The final argument sets each sensor's sample interval in seconds (5 and 30 here).
The two address arrays above represent your own eight-byte ROMs. The fake address
in the previous snippet demonstrates syntax and does not identify your hardware.

One manager owns the OneWire and DallasTemperature instances for a pin. Another
physical bus uses another manager with a different pin. Duplicate managers on
one pin are detected and rejected.

Construct the manager before its sensors; it must outlive them. ROM input is
copied. Loggers, names and inherited calibration tables are borrowed and must
remain alive. A null sensor logger inherits the manager's logger.

```cpp
TemperatureDS18B20Bus(uint8_t pin, ILogger* logger = nullptr,
                    const char* name = nullptr,
                    uint32_t first_reading_timeout_s = 5);

TemperatureDS18B20(TemperatureDS18B20Bus& bus,
                  const uint8_t* address = nullptr,
                  ILogger* logger = nullptr, const char* name = nullptr,
                  uint32_t sample_interval_s = 1);

// Specify both resolution and interval when overriding hardware resolution:
TemperatureDS18B20(TemperatureDS18B20Bus& bus, const uint8_t* address,
                  ILogger* logger, const char* name, uint8_t resolution_bits,
                  uint32_t sample_interval_s);
```

Without an address, selection filters for family 0x28, valid ROM CRC and readable
scratchpad, then chooses the lexicographically lowest ROM. Two automatic objects
on one bus select the **same** physical sensor; they do not claim successive
devices. Multiple automatic candidates cause a warning identifying the selection.
Selection persists during runtime faults. sensor.Begin explicitly reselects that
sensor; bus.Begin reselects all registered sensors. Stability across restart
depends on an unchanged responding device set; use an explicit ROM for fixed identity.

## Begin and Update

```cpp
void setup() {
  Serial.begin(115200);
  if (!bus.Begin()) Serial.println("No ready sensor; acquisition will retry");
}
void loop() {
  bus.Update(millis());  // Services every registered, initialized sensor.
}
```

Register callbacks and configure calibration/ranges before Begin to observe
initialization errors. The complete examples check those return values.

- bus.Begin discovers hardware and initializes every registered sensor. It returns
  true if at least one is ready. A missing or invalid configured sensor reports
  its own error while healthy peers continue.
- sensor.Begin initializes only that sensor when the bus is already initialized;
  on first use it initializes the bus and all registered sensors.
- Failed hardware discovery leaves the transport initialized, so Update retries
  automatically at each sensor's interval. A duplicate-pin manager must be removed and
  Begin called again. Begin during an active conversion or reentrant callback
  returns false without modifying that conversion.
- Construct/register sensors before Begin. A newly constructed object on an
  already initialized manager needs sensor.Begin while idle (or bus.Begin).
- Call bus.Update once per loop. sensor.Update delegates to its manager, preserving
  TemperatureBase polymorphism. Repeated calls with the same timestamp service
  the bus once, including with a zero sample interval.
- Begin does not publish fresh data. Base configuration, callbacks and historical
  readings persist. Following successful reinitialization, wait for a fresh
  callback/timestamp before treating old data as newly acquired.

The bus's first-reading timeout defaults to **5 seconds**. Pass a different value
in whole seconds as the fourth bus constructor argument, or 0 to disable it:

```cpp
TemperatureDS18B20Bus bus(4, nullptr, "Heating bus", 10); // 10 seconds
```

The same duration applies independently to each sensor initialized by Begin,
starting when its initialization begins. If no fresh reading has been accepted
by the deadline, Update reports Timeout for a sensor whose status is NoData (or
Ok from an earlier initialization); a more specific error is not overwritten.
The last accepted reading, if any, remains historical. A later accepted reading
restores Ok. This is a first-reading deadline, not an ongoing freshness timeout;
use IsUsable for the age of an accepted reading. Reinitializing a sensor starts
its deadline again. Timeout checks occur during Update and cannot interrupt
synchronous discovery, logging, reads or callbacks. Select a deadline that allows
for this work, the bus's slowest conversion, and the application's Update rate.
Timeouts above 4,294,967 seconds are clamped to that maximum, with a warning
when a logger is available, to fit the millisecond clock range.

When one or more sensors are due, the bus refreshes the bounded inventory and,
if a due sensor is ready, issues one broadcast Convert T. Every physical sensor
on the bus converts, even if it is not due. The bus waits for the slowest
physical DS18B20, then reads the due sensors' ROMs once each. With raw bus
diagnostics enabled (the default), it also reads all tracked ROMs for logging.
Due aliases share the raw result; each applies its own calibration/valid
interval and sends its own callbacks. Reads finish before callbacks begin.
Individual callbacks are dispatched sequentially.

| Resolution | Maximum conversion | Manager wait |
| --- | ---: | ---: |
| 9 bits | 93.75 ms | 96 ms |
| 10 bits | 187.5 ms | 190 ms |
| 11 bits | 375 ms | 377 ms |
| 12 bits / unknown | 750 ms | 752 ms |

Each sensor's constructor sets its sample interval in whole seconds (default 1).
Zero requests continuous acquisition, limited by conversion duration and other
bus work. Intervals are measured between that sensor's attempts; conversion time
is included, not added. A sensor becoming due during an active conversion waits
for a subsequent conversion. Exact timing depends on calls to Update and bus
work. Values above 4294967 seconds are clamped with a warning when the sensor is
initialized to prevent overflow when converted to the millis clock. The interval is
fixed for the lifetime of the sensor object.
Conversion waits, Update timestamps and IsUsable maximum ages remain in milliseconds.

The conversion clock starts after command transmission; completion also uses
actual millis(). Request intervals use unsigned elapsed-time arithmetic with the
supplied millis timestamp, including rollover. Failed attempts are throttled per sensor.
Call regularly; a pause spanning a complete clock wrap cannot be distinguished.

There are no bus transactions while conversion is pending. Discovery,
configuration, reads, callbacks and logging are synchronous and take time;
Dallas initialization also has short delays. No interrupt or hard-real-time
guarantee is provided. Access from one loop/task, or serialize all access
externally. Reentry is guarded, not multi-task concurrency. Do not create/destroy
a sensor or manager inside callbacks or logger calls.

The inventory holds **16 physical valid DS18B20 ROMs**, including unallocated
devices. Overflow reports an error and prevents broadcast conversion.
Pending conversions retain their starting inventory; devices attached afterward
are not read as participants in that cycle. Power changes/resets during a
conversion can still invalidate freshness. A genuine 85 C reading is accepted.
Presence, CRC and elapsed-time checks cannot prove every device received a command.

## Resolution and per-sensor state

Resolution 0 preserves hardware settings. Values 9..12 request RAM configuration,
with readback verification and EEPROM autosave disabled. Invalid nonzero values
warn and request 12 bits. Settings are checked/reapplied before acquisition,
including after sensor power loss.

A physical ROM has one resolution. If aliases request different resolutions,
the highest nonzero request wins deterministically. Lower-request aliases warn
once per effective override; GetEffectiveResolution reports the actual setting.
An alias requesting 0 accepts another alias's explicit configuration.

TemperatureBase still provides SetCalibration, SetValidInterval, OnUpdate,
GetState and IsUsable. Raw physical range is checked before calibration.
Errors retain the last accepted reading/time. Require status Ok and hasReading,
or use IsUsable(millis(), maximum_age_ms); retained values during errors are historical.

## Public API

| Object | Methods / meaning |
| --- | --- |
| Manager lifecycle | Begin(), Update(now_ms) |
| Manager inventory | GetPin(), GetDeviceCount(), GetSensorCount() |
| Manager conversion | GetConversionWaitMs(), IsConversionPending() |
| Manager diagnostics | SetBusDiagnostics(bool) |
| Sensor lifecycle | Begin(), Update(now_ms), IsReady() |
| Sensor identity | GetAddress(out), GetActiveAddress(out), GetAddress() |
| Sensor resolution | GetEffectiveResolution() |
| Sensor bus proxies | GetDeviceCount(), GetConversionWaitMs(), IsConversionPending(), SetBusDiagnostics(bool) |

GetDeviceCount counts physical valid DS18B20 ROMs in the last scan; GetSensorCount
counts registered objects. GetAddress() is a borrowed const pointer or nullptr
while unbound; the copying getters reject null output. A selected address remains
available on runtime disconnect. IsReady means bound/available/configured at the
latest attempt, not necessarily a current accepted temperature. Use IsUsable
for application decisions. Effective resolution is zero when unavailable.

## Logging

LoggingAndDiagnostics uses the supplied SerialLogger directly:
SerialLogger logger(Serial, LogLevel::Debug). The manager has a bus source/name;
sensor messages go through TemperatureBase with each sensor's name.
An ILogger must consume/copy source and message strings synchronously.

All logged ROM addresses use an eight-byte C++ initializer, preserving byte
order, leading zeroes and the CRC byte. For example, SerialLogger prints:

```text
[WARNING] [DS18B20Bus 'Room bus' pin=8] Unallocated DS18B20 ROM={0x28, 0xFF, 0x0B, 0xEB, 0x70, 0x14, 0x04, 0xBC} sensor objects=0
```

Copy the complete brace-delimited initializer into an address declaration:

```cpp
const uint8_t kAddress[8] = {0x28, 0xFF, 0x0B, 0xEB, 0x70, 0x14, 0x04, 0xBC};
```

The same format is used for binding, allocation inventory, automatic-selection,
raw-reading and error messages. An automatic sensor with no selected ROM reports
ROM=unselected.

| Level | Events |
| --- | --- |
| Debug | Allocated ROM inventory and raw values when every physical ROM is allocated; shared conversion start; accepted calibrated samples/callback activity through TemperatureBase |
| Info | Bus/sensor readiness, inventory changes, successful recovery |
| Warning | Unallocated ROMs and all physical inventory/raw rows while any ROM is unallocated; ambiguous automatic selection, invalid resolution fallback, lower-resolution aliases |
| Error | Missing/invalid configured ROM, read/CRC failure, no bus presence, parasite power, duplicate pin manager, capacity overflow, resolution verification or reading rejection |

Inventory messages label each physical ROM Allocated or Unallocated and show
how many sensor objects use it. A configured explicit address reserves its ROM;
an automatic object allocates its selected ROM. Allocation describes assignment,
independently of initialization/read success. The summary reports physical and
software object counts plus allocated/unallocated counts within the tracked
inventory (at most 16 ROMs).

If any physical ROM is unallocated, the summary and **all physical inventory and
raw-reading rows use Warning**, including rows for allocated ROMs. This covers
more physical devices than objects and aliases that leave another ROM unused.
For two physical sensors and one automatic object, raw messages look like:

```text
[WARNING] [DS18B20Bus 'Room bus' pin=8] ROM={0x28, 0xFF, 0x7F, 0x11, 0x71, 0x14, 0x04, 0x0F} allocation=allocated to 'Room' raw temperature=25.00 C
[WARNING] [DS18B20Bus 'Room bus' pin=8] ROM={0x28, 0xFF, 0xE1, 0xE9, 0x70, 0x14, 0x04, 0xDC} allocation=unallocated raw temperature=27.00 C
```

Allocated raw rows include the sensor object's GetName(), for example
allocation=allocated to 'Room'. Aliases produce one named row per object while
sharing one physical read. Unnamed/empty names use TemperatureBase's missing name
fallback. Names longer than 50 bytes show their first 50 bytes followed by ...;
the ROM initializer and temperature suffix remain complete.

When every physical ROM has an object, inventory/raw rows use Debug.
Two correct explicit-address objects matching two physical sensors do not warn
about each other. Automatic selection among multiple ROMs still warns about
ambiguity. Inventory messages occur at initialization or a changed sorted ROM
set/registration/selection. Enabled raw readings repeat at every conversion,
including their Warning level while allocation is incomplete.
Repeated identical runtime error context/status is suppressed; Begin resets
context for sensors it reinitializes.

Detailed raw diagnostics default to enabled. bus.SetBusDiagnostics(false)
suppresses all detailed readings and avoids reading unallocated devices.
Allocation/inventory warnings remain enabled. Calling this setting through a
sensor affects its entire bus. Base accepted/error notification semantics remain
unchanged.

## Examples, migration and validation

- BasicUsage: optional address, callback, shared bus Update and automatic recovery.
- CalibratedSensor: calibration/range, selected ROM, TemperatureBase and freshness.
- LoggingAndDiagnostics: real SerialLogger, resolution and bus diagnostics.

Each example keeps two commented alternatives: a fake kAddress immediately after
the pin definition block, and a sensor constructor using it. Replace the ROM and
replace the active sensor declaration before enabling the addressed alternative.

The five-argument constructor now interprets its final argument as the sample
interval in seconds. Existing calls that used that argument for resolution must
add an explicit interval: `sensor(bus, address, logger, name, 9, 1)` keeps a
9-bit resolution and one-second interval. Six-argument calls are unchanged.

The sensor constructor owns the sample interval. Move the fourth bus
argument to the sixth argument of each sensor that used that bus:

```cpp
// Previously: TemperatureDS18B20Bus bus(pin, logger, "bus", 5); // sample interval
TemperatureDS18B20Bus bus(pin, logger, "bus");
TemperatureDS18B20 sensor(bus, address, nullptr, "sensor", 0, 5);
```

The fourth bus argument now sets the first-reading timeout in seconds;
it is not a sample interval.

This is a source-breaking constructor change. A sensor with no explicit
interval defaults to one second.

Version 3.0 changed the sample interval to **whole seconds**.
When migrating from 2.x, divide previous millisecond values by 1000: a value of
1000 becomes 1, and 5000 becomes 5. Zero still selects the fastest acquisition
allowed by conversion and loop timing; fractional seconds are not supported.

For migration from 1.x, replace each pin-based sensor constructor with one shared
bus and pass that manager to every sensor on its pin. Set the sample interval
and resolution on each sensor. TemperatureBase consumer
interfaces and the SerialLogger example remain available.

See [host tests](tests/README.md), [validation](tests/VALIDATION.md), and
[Arduino build script](tests/Verify-Arduino.ps1). Original sibling libraries and
the supplied SerialLogger sources are used without modification.

Protocol and timings follow the
[DS18B20 data sheet](https://www.analog.com/media/en/technical-documentation/data-sheets/ds18b20.pdf).
The package follows the
[Arduino library specification](https://docs.arduino.cc/arduino-cli/library-specification/).
