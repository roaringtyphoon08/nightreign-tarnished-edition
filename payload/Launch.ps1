[CmdletBinding()]
param([switch]$CheckOnly,[switch]$ReportGame)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
# Installed beside the profile; identity is selected at launch, never packaged.
if (-not $CheckOnly -and (Get-Process nightreign -ErrorAction SilentlyContinue)) { throw 'Quit Nightreign before launching Tarnished.' }
function Plain([string]$Path) {
    $cursor = [IO.Path]::GetFullPath($Path)
    while ($cursor) {
        if ((Test-Path -LiteralPath $cursor) -and ((Get-Item -LiteralPath $cursor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Linked installation or player-data directories are not supported.'
        }
        $parent = [IO.Directory]::GetParent($cursor)
        if ($null -eq $parent) { break }; $cursor = $parent.FullName
    }
}
Plain $PSScriptRoot
$receiptPath=Join-Path $PSScriptRoot 'install-receipt.json'
Plain $receiptPath
if(-not(Test-Path -LiteralPath $receiptPath -PathType Leaf) -or (Get-Item -LiteralPath $receiptPath).Length -gt 4MB){throw 'Installation receipt is missing or invalid. Reinstall Tarnished.'}
$receipt=Get-Content -LiteralPath $receiptPath -Raw|ConvertFrom-Json
$pathField=$receipt.nightreign.PSObject.Properties['path']
if($pathField -and $pathField.Value){
    $game=[IO.Path]::GetFullPath([string]$pathField.Value)
}else{
    Import-Module (Join-Path $PSScriptRoot 'SteamFolders.psm1') -Force
    $nr=(Find-TarnishedGameFolders).Nightreign
    $choice=Join-Path $PSScriptRoot 'NightreignPath.txt'
    if(Test-Path -LiteralPath $choice -PathType Leaf){
        Plain $choice
        $nr=([IO.File]::ReadAllText($choice)).Trim().Trim('"')
    }
    if(!$nr -or $nr -notmatch '^[a-zA-Z]:[\\/]'){throw 'Nightreign was not found. Put its full Game folder path in NightreignPath.txt beside Launch.cmd.'}
    $game=[IO.Path]::GetFullPath($nr)
}
Plain $game
if(@($receipt.nightreign.files).Count -eq 0){throw 'Installation has no supported-game fingerprints.'}
foreach($row in $receipt.nightreign.files){
    if($row.path -notmatch '^[a-zA-Z0-9_.-]+$' -or $row.path -in @('.','..') -or $row.sha256 -notmatch '^[a-f0-9]{64}$'){throw 'Invalid game fingerprint in installation receipt.'}
    $file=Join-Path $game $row.path;Plain $file
    if(-not(Test-Path -LiteralPath $file -PathType Leaf) -or (Get-Item -LiteralPath $file).Length -ne $row.size -or (Get-FileHash -LiteralPath $file).Hash.ToLowerInvariant() -cne $row.sha256){throw 'Nightreign has changed since setup. This release supports only its tested game version; install a compatible mod release before playing.'}
}
$gameExe=Join-Path $game 'nightreign.exe'
if($ReportGame){Write-Output $game;exit 0}
if($CheckOnly){Write-Output 'Installed Nightreign files still match the supported release.';exit 0}
$steam = Get-ItemProperty -LiteralPath 'HKCU:\Software\Valve\Steam\ActiveProcess'
$rawActive = [int64]$steam.ActiveUser
if ($rawActive -lt [int32]::MinValue -or $rawActive -gt [uint32]::MaxValue) { throw 'Steam returned an invalid active account.' }
$active = [uint64]($rawActive -band 0xffffffffL)
if ($active -eq 0 -or $active -gt [uint32]::MaxValue) { throw 'Sign into Steam before launching Tarnished.' }
$individualBase = [uint64]::Parse('110000100000000', [Globalization.NumberStyles]::HexNumber)
$account = ($individualBase + $active).ToString([Globalization.CultureInfo]::InvariantCulture)
$data = Join-Path ([Environment]::GetFolderPath('ApplicationData')) ('Nightreign/' + $account)
Plain $data
if (-not (Test-Path -LiteralPath $data -PathType Container)) {
    throw 'Launch Nightreign normally once with the active Steam account, then close it and retry.'
}
$save = 'CHR_TARNISHED.sl2'
$profile = Join-Path $PSScriptRoot 'chr-preview.me3'
Plain $profile
$text = Get-Content -LiteralPath $profile -Raw
if ([regex]::Matches($text, '(?m)^savefile\s*=\s*"CHR_TARNISHED\.sl2"\s*$').Count -ne 1 -or
    [regex]::Matches($text, '(?m)^start_online\s*=\s*false\s*$').Count -ne 1) {
    throw 'The offline, isolated-save profile is missing or has been changed.'
}
$me3 = Join-Path $PSScriptRoot 'loader/me3.exe'
Plain $me3
if (-not (Test-Path -LiteralPath $me3 -PathType Leaf)) { throw 'The bundled mod loader is missing. Repair the installation.' }
$oldAccount = $env:CHR_TARNISHED_ACCOUNT; $oldSave = $env:CHR_TARNISHED_SAVEFILE
try {
    $env:CHR_TARNISHED_ACCOUNT = $account
    $env:CHR_TARNISHED_SAVEFILE = $save
    & $me3 launch -g nightreign --exe $gameExe -p $profile --online=false --savefile $save
    if ($LASTEXITCODE) { throw "Mod loader exited with code $LASTEXITCODE" }
} finally {
    $env:CHR_TARNISHED_ACCOUNT = $oldAccount
    $env:CHR_TARNISHED_SAVEFILE = $oldSave
}
