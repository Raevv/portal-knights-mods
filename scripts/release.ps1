# Builds everything and prepares dist\, the exact content of a GitHub release:
#   loader.zip, one zip per mod, all-mods.zip and mods.json
# Example: .\scripts\release.ps1 -Tag v1.0.0
param(
    [Parameter(Mandatory)][ValidatePattern('^v\d+\.\d+\.\d+$')][string]$Tag,
    [string]$Repository = 'Raevv/portal-knights-mods',
    [switch]$SkipBuild
)
. (Join-Path $PSScriptRoot 'common.ps1')
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

if (-not $SkipBuild) { & (Join-Path $PSScriptRoot 'build.ps1') -Clean }

$bin = Join-Path $BuildDir 'bin\Release'
$dist = Join-Path $RepoRoot 'dist'
$stage = Join-Path $BuildDir 'stage'
foreach ($d in $dist, $stage) {
    if (Test-Path $d) { Remove-Item $d -Recurse -Force }
    New-Item -ItemType Directory $d | Out-Null
}
$sourceUrl = "https://github.com/$Repository"
$licenseFiles = [ordered]@{
    'pk-modloader' = @('PK-ModLoader (JipZeonGit)', 'loader\LICENSE')
    'minhook'      = @('MinHook', 'shared\minhook\LICENSE.txt')
    'imgui'        = @('Dear ImGui', 'shared\imgui\LICENSE.txt')
}

function Get-Sha256([string]$Path) { (Get-FileHash $Path -Algorithm SHA256).Hash.ToLowerInvariant() }

# Same content, same zip: sorted names, forward slashes and a fixed date.
function New-Zip([string]$Folder, [string]$Zip) {
    $stream = [IO.File]::Create($Zip)
    $archive = New-Object IO.Compression.ZipArchive $stream, ([IO.Compression.ZipArchiveMode]::Create)
    try {
        $names = Get-ChildItem $Folder -Recurse -File | ForEach-Object { $_.FullName.Substring($Folder.Length + 1).Replace('\', '/') }
        foreach ($name in $names | Sort-Object) {
            $entry = $archive.CreateEntry($name, [IO.Compression.CompressionLevel]::Optimal)
            $entry.LastWriteTime = New-Object DateTimeOffset 2020, 1, 1, 0, 0, 0, ([TimeSpan]::Zero)
            $out = $entry.Open()
            $bytes = [IO.File]::ReadAllBytes((Join-Path $Folder $name))
            $out.Write($bytes, 0, $bytes.Length)
            $out.Dispose()
        }
    } finally { $archive.Dispose(); $stream.Dispose() }
}

# Windows PowerShell indents JSON in an unusual way: this gives two spaces per level.
function Format-Json([string]$Json) {
    $depth = 0
    $lines = foreach ($line in ($Json -split "`r?`n")) {
        $text = $line.Trim() -replace '^("(?:[^"\\]|\\.)*"):\s+', '$1: '
        if (-not $text) { continue }
        if ($text -match '^[\]}]') { $depth-- }
        ('  ' * $depth) + $text
        if ($text -match '[\[{]$') { $depth++ }
    }
    ($lines -join "`n") -replace '\[\s+\]', '[]'
}

# Copies the files of one package to its own folder, zips it and describes it.
function New-Package([string]$Folder, $Info) {
    $id = $Info.id
    $target = Join-Path $stage $id
    New-Item -ItemType Directory $target | Out-Null
    foreach ($f in $Info.files) {
        $from = if ($f.from.StartsWith('build:')) { Join-Path $bin $f.from.Substring(6) } else { Join-Path $Folder $f.from }
        $to = Join-Path $target $f.to
        New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
        Copy-Item $from $to
    }
    $text = "$($Info.name) $($Info.version)`n$sourceUrl`n`n===== Portal Knights Mods =====`n" + (Get-Content -Raw (Join-Path $RepoRoot 'LICENSE'))
    # The logger and the plugin interface used by every mod come from PK-ModLoader.
    foreach ($l in @('pk-modloader') + @($Info.licenses) | Select-Object -Unique) {
        $text += "`n===== $($licenseFiles[$l][0]) =====`n" + (Get-Content -Raw (Join-Path $RepoRoot $licenseFiles[$l][1]))
    }
    New-Item -ItemType Directory -Force "$target\mods\licenses" | Out-Null
    Write-Text "$target\mods\licenses\$id.txt" $text

    $zip = Join-Path $dist "$id.zip"
    New-Zip $target $zip
    $files = Get-ChildItem $target -Recurse -File | Sort-Object FullName | ForEach-Object {
        [ordered]@{ path = $_.FullName.Substring($target.Length + 1).Replace('\', '/'); size = $_.Length; sha256 = Get-Sha256 $_.FullName }
    }
    $entry = [ordered]@{ id = $id; name = $Info.name; description = $Info.description; version = $Info.version }
    if ($Info.status) { $entry.status = $Info.status; $entry.dependencies = @($Info.dependencies) }
    if ($Info.upstream) { $entry.upstream = $Info.upstream }
    $entry.files = @($files)
    $entry.configFiles = @($Info.configFiles)
    $entry.obsoleteFiles = @($Info.obsoleteFiles)
    $entry.downloadUrl = "$sourceUrl/releases/download/$Tag/$id.zip"
    $entry.size = (Get-Item $zip).Length
    $entry.sha256 = Get-Sha256 $zip
    $entry
}

$loader = New-Package (Join-Path $RepoRoot 'loader') (Get-Content -Raw (Join-Path $RepoRoot 'loader\loader.json') | ConvertFrom-Json)
$mods = foreach ($dir in Get-ChildItem (Join-Path $RepoRoot 'mods') -Directory | Sort-Object Name) {
    $info = Get-Content -Raw (Join-Path $dir.FullName 'mod.json') | ConvertFrom-Json
    if ($info.id -ne $dir.Name) { throw "mods\$($dir.Name)\mod.json: the id must be the folder name." }
    if ($info.status -notin 'stable', 'beta', 'not ready') { throw "$($info.id): unknown status '$($info.status)'." }
    # The version is also written in the DLL: both must match.
    $source = Get-ChildItem (Join-Path $dir.FullName 'src') -Filter main.cpp | Get-Content -Raw
    if (-not $source.Contains("`"$($info.version)`"")) { throw "$($info.id): version $($info.version) is not the one in src\main.cpp." }
    if ($info.status -eq 'not ready') { Write-Host "Skipped (not ready): $($info.id)"; continue }
    New-Package $dir.FullName $info
}

$all = Join-Path $stage 'all-mods'
New-Item -ItemType Directory $all | Out-Null
foreach ($id in @('loader') + @($mods | ForEach-Object { $_.id })) { Copy-Item (Join-Path $stage "$id\*") $all -Recurse -Force }
New-Zip $all (Join-Path $dist 'all-mods.zip')

$manifest = [ordered]@{
    schemaVersion = 1
    date          = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ')
    release       = $Tag
    game          = Get-Content -Raw (Join-Path $PSScriptRoot 'game.json') | ConvertFrom-Json
    loader        = $loader
    mods          = @($mods)
}
Write-Text (Join-Path $dist 'mods.json') ((Format-Json ($manifest | ConvertTo-Json -Depth 8)) + "`n")

& (Join-Path $PSScriptRoot 'test-release.ps1') -Tag $Tag -Repository $Repository
Write-Host "Ready: $dist" -ForegroundColor Green
