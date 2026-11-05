param(
  [ValidateSet('all', 'gateway', 'node')][string]$Target = 'all',
  [string]$CliPath = '',
  [switch]$RunTests
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$firmwareRoot = (Resolve-Path "$PSScriptRoot/..").Path
if (-not $CliPath) {
  $cliCommand = Get-Command arduino-cli -ErrorAction SilentlyContinue
  if ($cliCommand) { $CliPath = $cliCommand.Source }
  else { $CliPath = 'C:/Program Files/Arduino/resources/app/lib/backend/resources/arduino-cli.exe' }
}
if (-not (Test-Path -LiteralPath $CliPath)) { throw 'Instale Arduino CLI o indique -CliPath.' }
$buildRoot = Join-Path $firmwareRoot 'build'
New-Item -ItemType Directory -Force -Path $buildRoot | Out-Null
$localLibraries = Join-Path $firmwareRoot 'libraries'
& node "$PSScriptRoot/generate-web.cjs" --check
if ($LASTEXITCODE -ne 0) { throw 'Ejecute node firmware/scripts/generate-web.cjs antes de compilar.' }
# Paquete para Sketch > Include Library > Add .ZIP Library en Arduino IDE.
Compress-Archive -LiteralPath "$localLibraries/EcoLoRaCore" -DestinationPath "$buildRoot/EcoLoRaCore.zip" -Force
$targets = if ($Target -eq 'all') { @('gateway', 'node') } else { @($Target) }
foreach ($board in $targets) {
  $fqbn = if ($board -eq 'gateway') { 'esp32:esp32:esp32s3:CDCOnBoot=cdc' } else { 'esp32:esp32:esp32' }
  $log = Join-Path $buildRoot "$board-build.log"
  Write-Output "Compilando $board ($fqbn)..."
  # Capturar stderr como texto evita que PowerShell convierta warnings GCC en excepciones.
  $previousPreference = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  & $CliPath compile --fqbn $fqbn --libraries $localLibraries --build-path "$buildRoot/$board" --build-cache-path "$buildRoot/cache-$board" --warnings all --jobs 4 "$firmwareRoot/$board" 2>&1 | ForEach-Object { "$_" } | Set-Content -LiteralPath $log
  $compileResult = $LASTEXITCODE
  $ErrorActionPreference = $previousPreference
  if ($compileResult -ne 0) { Get-Content -LiteralPath $log -Tail 100; throw "Fallo la compilacion de $board. Log: $log" }
  Get-Content -LiteralPath $log | Select-String 'Sketch usa|Sketch uses|Globales usan|Global variables use'
}
if ($RunTests) { & "$firmwareRoot/tests/host/run.ps1" }
