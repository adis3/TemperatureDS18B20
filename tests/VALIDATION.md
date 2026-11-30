# Validation history

## Per-sensor sampling intervals (2026-11-30)

All three examples compile for Arduino Mega 2560 and ESP32 Dev Module with the
installed dependencies. The 22 host regression groups pass with Zig C++ 0.17.1,
`-std=c++11 -Wall -Wextra -Werror`, the real TemperatureBase implementation and
mocked buses. Physical hardware and electrical timing were not tested.

The results in the following section are historical: they predate the move to
per-sensor sampling intervals and do not validate the current source.

## Version 3.0.0

Date: 2026-11-15.

## Results

| Check | Result |
| --- | --- |
| Host regression suite, real TemperatureBase, mocked independent buses | PASS: all 18 groups |
| Native compiler warnings as errors | PASS: MSVC /W4 /WX |
| Arduino Mega 2560 LoggingAndDiagnostics | PASS: current named allocation diagnostics |
| ESP32 Dev Module LoggingAndDiagnostics | PASS: current named allocation diagnostics |
| BasicUsage and CalibratedSensor on Mega and ESP32 | PASS: earlier seconds-interval validation; not rebuilt for the allocation-logging change |
| Required library metadata and commented-address alternatives | PASS |
| Arduino build script syntax | PASS |
| Physical sensors / electrical timing | Not tested |
| ESP8266 target | Not compiled; core not installed |

The host suite specifically verifies two configured addresses sharing one
broadcast, one raw read per ROM, no normal-peer warnings, independent
calibration and publication, partial failures/recovery, automatic selection,
same-count topology replacement, independent bus managers, and callback reentry.
It also covers wait deadlines/rollover, aliases/resolution arbitration,
empty-bus recovery, overflow/power faults, pending sensor removal, and whole-second sampling/overflow protection.
The new ROM-log regression checks exact eight-byte C++ initializers in binding,
allocated/unallocated inventory, ambiguous selection, raw readings and errors.
It verifies byte order, leading zeroes, full error reasons and reading suffixes,
plus the unselected marker when no automatic address is available.
The allocation regression verifies Warning rows for every physical ROM when any
ROM is unused, a count summary, automatic selection, recovery to Debug with full
allocation, owner removal during conversion, aliases, three devices with two
objects, and disabled raw readings that preserve inventory warnings.
Named-owner cases verify one row per alias without extra physical reads, exact
Room labels, missing/empty name fallback, and 50-byte/truncated longer names
while preserving the ROM initializer and complete temperature suffix.
The complete group list is in driver_tests.cpp.

Sampling parameters and the stored interval are now whole seconds, default 1.
The new regression verifies the exact two-second deadline (conversion included),
the maximum supported interval and warning/clamping of oversized values.
Update timestamps, conversion waits and mocked clock values remain milliseconds.

## Resources

Whole-sketch static usage includes linked dependencies and core support.
It excludes peak stack, ISR stack and runtime heap usage.
LoggingAndDiagnostics was rebuilt on both targets after adding named allocation logs.
The other two examples' figures are from the earlier seconds-interval validation.

| Example | Mega flash bytes | Mega static RAM bytes | ESP32 flash bytes | ESP32 static RAM bytes |
| --- | ---: | ---: | ---: | ---: |
| BasicUsage | 19,366 | 2,388 | 285,636 | 22,620 |
| LoggingAndDiagnostics | 19,228 | 2,566 | 286,708 | 22,676 |
| CalibratedSensor | 20,190 | 2,409 | 286,476 | 22,628 |

The examples target Mega-class AVR memory: their static RAM exceeds the 2 KB
available on some smaller AVR boards. Those boards are not validated.
ESP32 application flash limit is 1,310,720 bytes in this configuration.

## Environment and diagnostics

- Arduino CLI 1.6.0.
- arduino:avr 1.8.8, FQBN arduino:avr:mega.
- esp32:esp32 3.3.12, FQBN esp32:esp32:esp32.
- TemperatureBase 1.0.0, ILogger 1.0.0, SerialLogger 1.0.0, OneWire 2.3.8.
- DallasTemperature metadata 4.0.6; installed header reports 4.0.5.
- MSVC 2022 Community 14.44 toolset, /std:c++14 /EHsc /W4 /WX.
- Actual installed SerialLogger sources are used for the example builds.

No warnings were identified in the new application/library sources. AVR core
new.cpp reports unused parameters. ESP32 builds report installed OneWire #undef
and ESP-IDF unsigned GPIO comparison warnings. Dependencies were not modified
to silence diagnostics.

An initial native link on the cloud-backed workspace failed while seeking an
object file. Compiling/linking in local temporary storage completed successfully.
The host and Arduino scripts therefore use local temporary build directories.
Native passing executables are copied to build/host; logs are in build/validation.
Windows rejects unsigned PowerShell scripts here; the Arduino checks use an
approved process-only execution-policy override without changing system policy.

## Repeat and scope

```powershell
.\tests\run-host-tests.cmd
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\Verify-Arduino.ps1
```

The PowerShell script accepts ArduinoCli, ConfigFile and Boards parameters,
selects this library explicitly, enables all compiler warnings and checks exit
codes. It compiles every sketch in examples for each requested target.
See tests/README.md for the portable g++ host command.

Mocks validate manager/driver decisions and real TemperatureBase integration,
not electrical reliability or every detail of the actual OneWire/Dallas drivers.
Board builds validate actual dependency APIs and linking. No firmware was uploaded.
Real hardware validation should exercise two correct explicit ROMs, missing-peer
recovery, power/resolution changes, and your actual logger and wiring.
