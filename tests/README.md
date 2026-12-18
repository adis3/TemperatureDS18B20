# Shared-bus regression tests

The tests compile the actual driver and manager with the real sibling
TemperatureBase implementation and ILogger API. Only Arduino time, OneWire and
DallasTemperature are mocked. Mock buses are independent by pin.

On Windows run tests\run-host-tests.cmd from a terminal. It uses cl on PATH or
Visual Studio 2022 Community's vcvars64.bat, with /W4 /WX. Native build outputs
are written to %TEMP%\TemperatureDS18B20-host-tests-v2 to avoid cloud-drive
object-file synchronization errors; the passing executable is copied to build/host.

With g++ and the same sibling library layout, from the library root:

```sh
mkdir -p build/host
g++ -std=c++11 -Wall -Wextra -Werror -Itests/mocks -Isrc \
  -I../TemperatureBase/src -I../ILogger/src tests/driver_tests.cpp \
  src/TemperatureDS18B20.cpp src/TemperatureDS18B20Bus.cpp \
  ../TemperatureBase/src/TemperatureBase.cpp -o build/host/driver_tests
./build/host/driver_tests
```

The groups cover two explicit-address objects without peer warnings,
automatic selection and copied ROM/family/CRC validation, empty-bus and partial
failure recovery, fixed identity and targeted Begin, sorted topology changes,
the pending conversion inventory snapshot, shared read caching and independent
calibration, duplicate-ROM resolution arbitration, wait boundaries, post-command
timing, rollover, independent buses, duplicate-pin rejection, read/CRC/presence
failure, power/capacity/configuration errors, physical limits, callback/logger
reentry, repeated zero-interval updates, whole-second scheduling/overflow limits,
independent sensor intervals, the application's five- and fifteen-second intervals
and multiple callbacks for unchanged readings, aliases and retry scheduling, a sensor becoming
due during a conversion, registration/destruction behavior, and exact pasteable eight-byte ROM logs
(including leading zeroes, full error reasons, raw-reading suffixes and unselected
addresses). Allocation tests cover one automatic object on a two-sensor bus,
all-allocated recovery to Debug, owner removal during conversion, aliases,
three physical sensors with two objects, and disabled raw diagnostics with
preserved inventory warnings. Named-owner cases cover aliases without extra
physical reads, missing/empty names, 50-byte names and explicit truncation of
longer names without losing the reading suffix. Mock clock values and conversion
waits remain milliseconds; constructor sampling intervals are whole seconds.
First-reading timeout coverage includes the default and disabled settings,
deadline boundaries and clock rollover, pending conversions, initialization and
read overhead, error preservation, reinitialization, recovery, and the maximum
whole-second timeout and overflow clamp.

Physical sensor reads, electrical timings and the complete behavior of real
OneWire/DallasTemperature are not simulated. Arduino builds use the installed
real libraries; repeat them with tests/Verify-Arduino.ps1. The script accepts
ArduinoCli, ConfigFile and Boards parameters. Default targets are Mega and ESP32,
with local temporary build directories and logs in build/validation.
If Windows blocks unsigned scripts, run a process-only override (no persistent
policy change):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\Verify-Arduino.ps1
```

Do not create/destroy product objects inside callbacks; TemperatureBase
notifications and manager lifetime are not designed for that.
