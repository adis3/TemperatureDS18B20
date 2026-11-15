param(
    [string]$ArduinoCli = 'C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe',
    [string]$ConfigFile = (Join-Path $env:USERPROFILE '.arduinoIDE\arduino-cli.yaml'),
    [string[]]$Boards = @('arduino:avr:mega', 'esp32:esp32:esp32')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$logRoot = Join-Path $root 'build\validation'
$localBuildRoot = Join-Path $env:TEMP 'TemperatureDS18B20-arduino-v2'
New-Item -ItemType Directory -Force $logRoot, $localBuildRoot | Out-Null
if (!(Test-Path -LiteralPath $ArduinoCli)) { throw "Arduino CLI not found: $ArduinoCli" }
if (!(Test-Path -LiteralPath $ConfigFile)) { throw "Arduino CLI configuration not found: $ConfigFile" }
foreach ($board in $Boards) {
    $tag = $board.Replace(':', '-')
    foreach ($example in Get-ChildItem (Join-Path $root 'examples') -Directory) {
        $build = Join-Path $localBuildRoot ($tag + '-' + $example.Name)
        $log = Join-Path $logRoot ($tag + '-' + $example.Name + '.log')
        $ErrorActionPreference = 'Continue'
        $output = & $ArduinoCli compile --fqbn $board --config-file $ConfigFile --library $root --build-path $build --warnings all $example.FullName 2>&1
        $result = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        $output | ForEach-Object { "$_" } | Set-Content -Encoding utf8 $log
        if ($result -ne 0) { throw "Build failed: $board / $($example.Name). See $log" }
        Write-Output "PASS: $board / $($example.Name)"
        $output | Select-String 'Sketch uses|Global variables'
    }
}
