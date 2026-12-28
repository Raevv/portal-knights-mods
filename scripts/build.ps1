# Builds the loader, every mod and the test programs into build\.
param([switch]$Clean)
. (Join-Path $PSScriptRoot 'common.ps1')

if ($Clean -and (Test-Path $BuildDir)) { Remove-Item $BuildDir -Recurse -Force }
$cmake = Find-CMake
& $cmake -S $RepoRoot -B $BuildDir -G 'Visual Studio 17 2022' -A x64 | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }
& $cmake --build $BuildDir --config Release --parallel -- /v:minimal /nologo | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }
Write-Host "Built: $BuildDir\bin\Release" -ForegroundColor Green
