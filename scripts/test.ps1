# Runs every test program, without the game. Some of them open a small window for a moment.
# Each run gets its own folder, build\test-run\<name>, with copies of the DLLs it needs.
param([string]$Only = '*')
. (Join-Path $PSScriptRoot 'common.ps1')

$bin = Join-Path $BuildDir 'bin\Release'
$testBin = Join-Path $BuildDir 'test-bin\Release'
$runs = @(
    @{ Name = 'compass';          Exe = 'compass_test';   Dlls = 'PK_Compass' }
    @{ Name = 'graphics';         Exe = 'graphics_test';  Dlls = 'pk-graphics' }
    @{ Name = 'graphics-msaa';    Exe = 'graphics_test';  Dlls = 'pk-graphics'; Mode = 'msaa' }
    @{ Name = 'graphics-bloom';   Exe = 'graphics_test';  Dlls = 'pk-graphics'; Mode = 'bloom' }
    @{ Name = 'graphics-exposure'; Exe = 'graphics_test'; Dlls = 'pk-graphics'; Mode = 'exposure' }
    @{ Name = 'graphics-exposure-time'; Exe = 'graphics_test'; Dlls = 'pk-graphics'; Mode = 'exposure-time' }
    @{ Name = 'graphics-mods';    Exe = 'graphics_test';  Dlls = 'pk-graphics', 'PK_Compass', 'PK_Craft', 'PK_Sort', 'PK_Stash'; Mode = 'mods' }
    @{ Name = 'sort-plan';        Exe = 'sort_plan_test'; Dlls = @() }
    @{ Name = 'sort-inventory';   Exe = 'inventory_test'; Dlls = 'PK_Sort' }
    @{ Name = 'sort-execution';   Exe = 'execution_test'; Dlls = 'PK_Sort' }
    @{ Name = 'sort-button';      Exe = 'button_test';    Dlls = 'PK_Sort', 'PK_Compass'; Image = $true }
    @{ Name = 'craft-chests';     Exe = 'chests_test';    Dlls = 'PK_Craft' }
    @{ Name = 'craft-together';   Exe = 'together_test';  Dlls = 'PK_Craft', 'PK_Sort' }
    @{ Name = 'relief';           Exe = 'relief_test' }
    @{ Name = 'default-config';   Exe = 'default_config_test'; Dlls = 'pk-graphics', 'PK_Craft', 'PK_Sort', 'PK_Stash'; Configs = $true }
    @{ Name = 'movement';         Exe = 'movement_test';  Dlls = 'Better_Movement'; Configs = $true }
    @{ Name = 'quick-slots';      Exe = 'quick_slots_test'; Dlls = 'PK_QuickSlots', 'PK_Craft' }
    @{ Name = 'menu';             Exe = 'menu_test';      Dlls = 'dinput8'; Plugins = 'test_bad', 'test_graphics', 'test_movement', 'test_stash', 'test_unusual'; Configs = $true }
    @{ Name = 'menu-empty';       Exe = 'menu_test';      Dlls = 'dinput8'; Mode = 'empty' }
    @{ Name = 'mod-settings';     Exe = 'mod_settings_test'; Dlls = 'pk-graphics', 'PK_Compass', 'PK_Craft', 'PK_Sort', 'PK_Stash', 'Better_Movement', 'PK_Relief', 'PK_QuickSlots'; Configs = $true }
    foreach ($m in 'normal', 'undo', 'failures', 'elsewhere', 'coop', 'guest') {
        @{ Name = "craft-$m"; Exe = 'transfer_test'; Dlls = 'PK_Craft'; Mode = $m }
    }
    foreach ($m in 'normal', 'coop', 'failures') { @{ Name = "stash-$m"; Exe = 'stash_test'; Dlls = 'PK_Stash'; Mode = $m } }
    @{ Name = 'stash-button';     Exe = 'stash_test';     Dlls = 'PK_Stash', 'PK_Compass', 'PK_Craft', 'PK_Sort'; Mode = 'button' }
) | Where-Object { $_.Name -like $Only }

$failed = @()
function Start-Run($run) {
    $dir = Join-Path $BuildDir "test-run\$($run.Name)"
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
    New-Item -ItemType Directory -Force $dir, "$dir\config" | Out-Null
    foreach ($d in $run.Dlls) { Copy-Item (Join-Path $bin "$d.dll") $dir }
    Copy-Item (Join-Path $testBin "$($run.Exe).exe") $dir
    if ($run.Plugins) {
        New-Item -ItemType Directory -Force "$dir\mods\plugins" | Out-Null
        foreach ($p in $run.Plugins) { Copy-Item (Join-Path $testBin "$p.dll") "$dir\mods\plugins" }
        # The old mod that the loader replaces: it must be ignored.
        Copy-Item (Join-Path $testBin 'test_stash.dll') "$dir\mods\plugins\PK_Menu.dll"
    }
    if ($run.Image) { Copy-Item (Join-Path $RepoRoot 'mods\pk-sort\config\pk_sort_button.png') "$dir\config" }
    if ($run.Configs) { Copy-Item (Join-Path $RepoRoot 'mods\*\config\*.ini') "$dir\config" }
    if ($run.Exe -eq 'graphics_test') { Copy-Item (Join-Path $RepoRoot 'mods\pk-graphics\src\shaders') $dir -Recurse }
    $options = @{}
    if ($run.Mode) { $options.ArgumentList = $run.Mode }
    $p = Start-Process (Join-Path $dir "$($run.Exe).exe") @options -WorkingDirectory $dir -RedirectStandardOutput "$dir\output.txt" -NoNewWindow -PassThru
    $null = $p.Handle  # without this, ExitCode stays empty
    [pscustomobject]@{ Name = $run.Name; Process = $p; Output = "$dir\output.txt" }
}
function Complete-Run($r) {
    if (-not $r.Process.WaitForExit(300000)) { $r.Process.Kill(); $code = 'timeout' } else { $code = $r.Process.ExitCode }
    if ($r.Name -eq 'stash-button' -and $code -eq 0) {
        # PK Compass has just created its settings file: it must be the one of the repository.
        $created = Join-Path (Split-Path $r.Output) 'mods\config\pk_compass.ini'
        if ((Get-FileHash $created).Hash -ne (Get-FileHash (Join-Path $RepoRoot 'mods\pk-compass\config\pk_compass.ini')).Hash) { $code = 'pk_compass.ini differs' }
    }
    if ($code -eq 0) { Write-Host "PASS  $($r.Name)" -ForegroundColor Green; return }
    Write-Host "FAIL  $($r.Name) ($code)" -ForegroundColor Red
    Get-Content $r.Output | Where-Object { $_ -notmatch '^(OK|\[ OK)' } | Select-Object -First 60 | Out-Host
    $script:failed += $r.Name
}

# Tests that use the mouse or measure the screen run one by one. The others run
# at the same time, since most of their duration is spent waiting.
$alone = $runs | Where-Object { $_.Exe -in 'compass_test', 'button_test', 'quick_slots_test' -or $_.Mode -eq 'button' }
$others = $runs | Where-Object { $_ -notin $alone }
$started = foreach ($r in $others) { Start-Run $r }
foreach ($r in $alone) { Complete-Run (Start-Run $r) }
foreach ($r in $started) { Complete-Run $r }

if ($failed) { throw "Failed: $($failed -join ', ')" }
Write-Host "All $(@($runs).Count) test runs passed." -ForegroundColor Green
