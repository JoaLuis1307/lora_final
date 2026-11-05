param(
  [string]$ArduinoJsonPath = "$env:USERPROFILE/Documents/Arduino/libraries/ArduinoJson/src"
)
$ErrorActionPreference = 'Stop'
$firmwareRoot = (Resolve-Path "$PSScriptRoot/../..").Path
$testBuild = Join-Path $firmwareRoot 'build/host-tests'
New-Item -ItemType Directory -Force -Path $testBuild | Out-Null
$common = @('-std=c++17', '-Wall', '-Wextra', '-Werror', "-I$PSScriptRoot/stubs", "-I$ArduinoJsonPath", "-I$firmwareRoot/libraries/EcoLoRaCore/src")
$gatewayFiles = @(
  "$PSScriptRoot/gateway_test.cpp",
  "$firmwareRoot/gateway/src/services/parser_service.cpp",
  "$firmwareRoot/gateway/src/services/router_service.cpp",
  "$firmwareRoot/gateway/src/services/node_store.cpp"
  "$firmwareRoot/gateway/src/domain/node_registry.cpp"
  "$firmwareRoot/gateway/src/storage/node_repository.cpp"
  "$firmwareRoot/gateway/src/services/mqtt_outbox.cpp"
  "$firmwareRoot/gateway/src/services/command_dispatcher.cpp"
)
& g++ @common @gatewayFiles '-o' "$testBuild/gateway_test.exe"
if ($LASTEXITCODE -ne 0) { throw 'No se compilaron las pruebas del gateway' }
& "$testBuild/gateway_test.exe"
if ($LASTEXITCODE -ne 0) { throw 'Fallaron las pruebas del gateway' }
$nodeFiles = @(
  "$PSScriptRoot/node_test.cpp",
  "$firmwareRoot/node/src/services/battery_service.cpp",
  "$firmwareRoot/node/src/services/report_service.cpp",
  "$firmwareRoot/node/src/services/command_service.cpp",
  "$firmwareRoot/node/src/drivers/button_driver.cpp"
)
& g++ @common @nodeFiles '-o' "$testBuild/node_test.exe"
if ($LASTEXITCODE -ne 0) { throw 'No se compilaron las pruebas del nodo' }
& "$testBuild/node_test.exe"
if ($LASTEXITCODE -ne 0) { throw 'Fallaron las pruebas del nodo' }
$managementFiles = @(
  "$PSScriptRoot/management_test.cpp",
  "$firmwareRoot/gateway/src/domain/node_registry.cpp",
  "$firmwareRoot/gateway/src/storage/node_repository.cpp",
  "$firmwareRoot/gateway/src/services/node_store.cpp",
  "$firmwareRoot/gateway/src/services/command_dispatcher.cpp"
)
& g++ @common @managementFiles '-o' "$testBuild/management_test.exe"
if ($LASTEXITCODE -ne 0) { throw 'No se compilaron las pruebas de administracion' }
& "$testBuild/management_test.exe"
if ($LASTEXITCODE -ne 0) { throw 'Fallaron las pruebas de administracion' }
$integrationFiles = @(
  "$PSScriptRoot/protocol_integration_test.cpp",
  "$firmwareRoot/node/src/services/report_service.cpp",
  "$firmwareRoot/node/src/services/command_service.cpp"
) + $gatewayFiles[1..($gatewayFiles.Count-1)]
& g++ @common @integrationFiles '-o' "$testBuild/protocol_integration_test.exe"
if ($LASTEXITCODE -ne 0) { throw 'No se compilaron las pruebas de integracion' }
& "$testBuild/protocol_integration_test.exe"
if ($LASTEXITCODE -ne 0) { throw 'Fallaron las pruebas de integracion' }
foreach ($target in @('gateway', 'node')) {
  $defines = @()
  if ($target -eq 'node') { $defines += '-DTEST_NODE_RADIO' }
  & g++ @common @defines "$PSScriptRoot/radio_test.cpp" "$firmwareRoot/$target/src/drivers/lora_driver.cpp" '-o' "$testBuild/radio-$target.exe"
  if ($LASTEXITCODE -ne 0) { throw "No se compilaron las pruebas de radio: $target" }
  & "$testBuild/radio-$target.exe"
  if ($LASTEXITCODE -ne 0) { throw "Fallaron las pruebas de radio: $target" }
}
