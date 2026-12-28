# Helpers shared by the other scripts.
$ErrorActionPreference = 'Stop'
$RepoRoot = Split-Path $PSScriptRoot
$BuildDir = Join-Path $RepoRoot 'build'

function Find-CMake {
    $onPath = Get-Command cmake -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        foreach ($vs in & $vswhere -products * -property installationPath) {
            $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if (Test-Path $cmake) { return $cmake }
        }
    }
    throw 'CMake not found. Install the Visual Studio 2022 Build Tools with "Desktop development with C++".'
}

# Files are written as UTF-8 without BOM, with Unix line endings.
function Write-Text([string]$Path, [string]$Text) {
    [IO.File]::WriteAllText($Path, ($Text -replace "`r`n", "`n"), (New-Object Text.UTF8Encoding $false))
}
