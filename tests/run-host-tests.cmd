@echo off
setlocal
where cl >nul 2>&1
if errorlevel 1 call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
where cl >nul 2>&1
if errorlevel 1 exit /b 1
pushd "%~dp0.."
rem Link locally: cloud-backed folders can expose incomplete .obj files.
set "TEST_BUILD_DIR=%TEMP%\TemperatureDS18B20-host-tests-v2"
if not exist "%TEST_BUILD_DIR%" mkdir "%TEST_BUILD_DIR%"
cl /nologo /std:c++14 /EHsc /W4 /WX /D_CRT_SECURE_NO_WARNINGS /Itests\mocks /Isrc /I"..\TemperatureBase\src" /I"..\ILogger\src" tests\driver_tests.cpp src\TemperatureDS18B20.cpp src\TemperatureDS18B20Bus.cpp "..\TemperatureBase\src\TemperatureBase.cpp" /Fe"%TEST_BUILD_DIR%\driver_tests.exe" /Fo"%TEST_BUILD_DIR%\\"
if errorlevel 1 goto failed
"%TEST_BUILD_DIR%\driver_tests.exe"
if errorlevel 1 goto failed
if not exist "build\host" mkdir "build\host"
copy /y "%TEST_BUILD_DIR%\driver_tests.exe" "build\host\driver_tests.exe" >nul
if errorlevel 1 goto failed
popd
exit /b 0
:failed
popd
exit /b 1
