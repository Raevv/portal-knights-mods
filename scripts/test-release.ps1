# Installs every zip of dist\ in a fake game folder and checks it against mods.json.
# With -Download, the files come from the published release instead, without signing in.
param([string]$Tag, [string]$Repository = 'Raevv/portal-knights-mods', [switch]$Download)
. (Join-Path $PSScriptRoot 'common.ps1')
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$dist = Join-Path $RepoRoot 'dist'
$work = Join-Path $BuildDir 'release-test'
if (Test-Path $work) { Remove-Item $work -Recurse -Force }
New-Item -ItemType Directory $work | Out-Null
$script:checks = 0
function Assert([bool]$Ok, [string]$What) { if (-not $Ok) { throw "FAILED: $What" }; $script:checks++ }
function Get-Sha256([string]$Path) { (Get-FileHash $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
function Get-Remote([string]$Url, [string]$To) { (New-Object Net.WebClient).DownloadFile($Url, $To) }

if ($Download) {
    $dist = Join-Path $work 'download'
    New-Item -ItemType Directory $dist | Out-Null
    Get-Remote "https://github.com/$Repository/releases/latest/download/mods.json" "$dist\mods.json"
}
$manifest = Get-Content -Raw "$dist\mods.json" | ConvertFrom-Json
Assert ($manifest.schemaVersion -eq 1) 'schemaVersion is 1'
if ($Tag) { Assert ($manifest.release -eq $Tag) "release is $Tag" }
$packages = @($manifest.loader) + @($manifest.mods)
Assert ((@($packages.id) | Select-Object -Unique).Count -eq $packages.Count) 'ids are unique'
if ($Download) {
    foreach ($p in $packages) { Get-Remote $p.downloadUrl "$dist\$($p.id).zip" }
    Get-Remote "https://github.com/$Repository/releases/download/$($manifest.release)/all-mods.zip" "$dist\all-mods.zip"
}

# A game folder with a file at each place the mods must never touch.
function New-FakeGame([string]$Name) {
    $game = Join-Path $work $Name
    New-Item -ItemType Directory -Force "$game\mods\config" | Out-Null
    Set-Content "$game\portal_knights_x64.exe" 'fake game'
    Set-Content "$game\mods\config\my_settings.ini" 'keep me'
    $game
}
function Install-Zip([string]$Zip, [string]$Game) {
    $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        foreach ($e in $archive.Entries) {
            Assert ($e.FullName -notmatch '\\|^/|:|(^|/)\.\.(/|$)') "safe path: $($e.FullName)"
            Assert ($e.FullName -eq 'dinput8.dll' -or $e.FullName -match '^mods/(plugins|config|licenses)/') "expected folder: $($e.FullName)"
            $to = Join-Path $Game $e.FullName
            Assert (-not (Test-Path $to)) "no other package installs $($e.FullName)"
            New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($e, $to)
        }
    } finally { $archive.Dispose() }
}
function Get-Files([string]$Game) { @(Get-ChildItem $Game -Recurse -File | ForEach-Object { $_.FullName.Substring($Game.Length + 1).Replace('\', '/') } | Sort-Object) }

$together = New-FakeGame 'one-by-one'
foreach ($p in $packages) {
    $zip = "$dist\$($p.id).zip"
    Assert ((Get-Item $zip).Length -eq $p.size) "$($p.id): zip size"
    Assert ((Get-Sha256 $zip) -eq $p.sha256) "$($p.id): zip SHA-256"
    Assert ($p.downloadUrl -eq "https://github.com/$Repository/releases/download/$($manifest.release)/$($p.id).zip") "$($p.id): download link"
    foreach ($d in $p.dependencies) { Assert ($d -in $packages.id) "$($p.id): dependency $d exists" }

    $game = New-FakeGame $p.id
    $before = Get-Files $game
    Install-Zip $zip $game
    $added = @(Get-Files $game | Where-Object { $_ -notin $before })
    Assert (-not (Compare-Object $added @($p.files.path))) "$($p.id): installs exactly the listed files"
    foreach ($f in $p.files) {
        $path = Join-Path $game $f.path
        Assert ((Get-Item $path).Length -eq $f.size) "$($p.id): size of $($f.path)"
        Assert ((Get-Sha256 $path) -eq $f.sha256) "$($p.id): SHA-256 of $($f.path)"
    }
    # Removing the listed files gives back the original folder.
    foreach ($f in $p.files) { Remove-Item (Join-Path $game $f.path) }
    Assert (-not (Compare-Object (Get-Files $game) $before)) "$($p.id): clean removal"
    Install-Zip $zip $together
    Write-Host "OK    $($p.id) $($p.version)"
}
$allMods = New-FakeGame 'all-mods'
Install-Zip "$dist\all-mods.zip" $allMods
Assert (-not (Compare-Object (Get-Files $together) (Get-Files $allMods))) 'all-mods.zip holds every package'
foreach ($f in Get-Files $allMods) { Assert ((Get-Sha256 (Join-Path $allMods $f)) -eq (Get-Sha256 (Join-Path $together $f))) "all-mods.zip: $f" }
Write-Host "OK    all-mods.zip"
Write-Host "Release test passed ($script:checks checks)." -ForegroundColor Green
