# Looks for things that must never be published: in the files, in the whole Git history
# and in the files prepared for a release (dist\).
. (Join-Path $PSScriptRoot 'common.ps1')
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
Set-Location $RepoRoot
$script:problems = @()
function Add-Problem([string]$Text) { $script:problems += $Text; Write-Host "PROBLEM  $Text" -ForegroundColor Red }

$badNames = '(?i)(\.(dll|exe|lib|obj|pdb|zip|7z|kfc\w*|ksp|gpr|rep|ct|dmp|log|bmp|sav)$|(^|/)(reference|captures|partage|build|dist)/|(^|/)NOTES\.md$|portal_knights|steam_api|\.env$)'
$allowedImages = 'mods/pk-sort/config/pk_sort_button.png', 'mods/pk-quick-slots/src/slot.png'
$badText = [ordered]@{
    'personal folder' = '(?i)[a-z]:[\\/]+(users|documents and settings|dev)[\\/]+\w'
    'e-mail address'  = '(?i)\b[\w.+-]+@(?!users\.noreply\.github\.com|anthropic\.com)[\w-]+\.(com|net|org|fr|io)\b'
    'secret'          = '(ghp_|gho_|github_pat_|sk-ant-|AKIA)[A-Za-z0-9_-]{12,}|-----BEGIN [A-Z ]*PRIVATE KEY|(?i)\b(password|passwd|api_?key|secret|token)\s*[:=]\s*["''][^"'']{6,}'
    'reserved rights' = '(?i)all rights reserved'
}
# Licenses and unmodified libraries: their own notices are expected.
$thirdParty = '^(shared/(minhook|imgui)/|LICENSE|loader/LICENSE)'
# These two describe the rules.
$ruleFiles = 'scripts/check-repo.ps1', 'docs/CONTRIBUTING.md'

function Test-Content([string]$Where, [string]$Path, [string]$Text) {
    foreach ($rule in $badText.GetEnumerator()) {
        if ($rule.Key -in 'reserved rights', 'e-mail address' -and $Path -match $thirdParty) { continue }
        if ($Path -in $ruleFiles) { continue }
        $m = [regex]::Match($Text, $rule.Value)
        if ($m.Success) { Add-Problem "$Where $Path : $($rule.Key) '$($m.Value)'" }
    }
}

# 1. Every version of every file that Git knows, plus the files not committed yet.
$seen = @{}
$latin1 = [Text.Encoding]::GetEncoding(28591)
foreach ($path in git ls-files --cached --others --exclude-standard) {
    if ($path -match $badNames) { Add-Problem "file $path" }
    if ($path -match '\.(png|jpg|jpeg|gif|ico)$' -and $path -notin $allowedImages) { Add-Problem "unexpected image $path" }
    if (Test-Path -LiteralPath $path) { Test-Content 'file' $path $latin1.GetString([IO.File]::ReadAllBytes((Join-Path $RepoRoot $path))) }
}
$current = @{}
git ls-files -s | ForEach-Object { $current[($_ -split '\s+')[1]] = $true }
if (git rev-list --all -n 1 2>$null) {
    foreach ($line in git rev-list --all --objects) {
        $sha, $path = $line -split ' ', 2
        if (-not $path -or $seen[$sha]) { continue }
        $seen[$sha] = $true
        if ($path -match $badNames) { Add-Problem "history: $path" }
        if ($current[$sha] -or (git cat-file -t $sha) -ne 'blob') { continue }
        Test-Content 'history' $path ((git cat-file -p $sha) -join "`n")
    }
    foreach ($address in git log --all --format='%ae%n%ce' | Sort-Object -Unique) {
        if ($address -notmatch '@users\.noreply\.github\.com$|^noreply@github\.com$') { Add-Problem "commit address $address" }
    }
    Test-Content 'commit' 'messages' ((git log --all --format='%B') -join "`n")
}

# 2. The release: exactly the expected files, and nothing personal inside the DLLs.
$dist = Join-Path $RepoRoot 'dist'
$binaries = 0
if (Test-Path $dist) {
    foreach ($zip in Get-ChildItem $dist -Filter *.zip) {
        $archive = [IO.Compression.ZipFile]::OpenRead($zip.FullName)
        foreach ($e in $archive.Entries) {
            if ($e.FullName -notmatch '^(dinput8\.dll|mods/plugins/[\w-]+\.dll|mods/config/pk_sort_button\.png|mods/licenses/[\w-]+\.txt)$') {
                Add-Problem "$($zip.Name) contains $($e.FullName)"
            }
            if ($e.FullName -notlike '*.dll') { continue }
            $binaries++
            $memory = New-Object IO.MemoryStream
            $s = $e.Open(); $s.CopyTo($memory); $s.Dispose()
            $bytes = $memory.ToArray()
            Test-Content $zip.Name $e.FullName $latin1.GetString($bytes)
            Test-Content "$($zip.Name) (UTF-16)" $e.FullName ([Text.Encoding]::Unicode.GetString($bytes))
        }
        $archive.Dispose()
    }
    Test-Content 'release' 'mods.json' (Get-Content -Raw (Join-Path $dist 'mods.json'))
}

if ($script:problems) { throw "$($script:problems.Count) problem(s) found." }
Write-Host "Nothing found: $(@(git ls-files --cached --others --exclude-standard).Count) files, $($seen.Count) objects in the history, $binaries DLLs in the zips." -ForegroundColor Green
