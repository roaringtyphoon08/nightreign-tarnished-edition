Set-StrictMode -Version Latest
# Discovery is a suggestion. Check every fingerprint again before installation.
function Find-TarnishedGameFolders {
    [CmdletBinding()]
    param([string]$SteamRoot)
    if (-not $SteamRoot) {
        try { $SteamRoot=(Get-ItemProperty -LiteralPath 'HKCU:\Software\Valve\Steam' -Name SteamPath -ErrorAction Stop).SteamPath }
        catch { $SteamRoot = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Steam' }
    }
    $games = @{EldenRing='';Nightreign=''}
    if (-not $SteamRoot -or $SteamRoot -notmatch '^[A-Za-z]:[\\/]') { return $games }
    $libraries = @($SteamRoot)
    $file = Join-Path $SteamRoot 'steamapps/libraryfolders.vdf'
    try {
        if ((Get-Item -LiteralPath $file -ErrorAction Stop).Length -le 1MB) {
            foreach ($line in [IO.File]::ReadLines($file)) {
                if ($line -match '^\s*"path"\s*"([a-z]:[\\/][^"]*)"\s*$') {
                    $libraries += $Matches[1].Replace('\\','\')
                }
            }
        }
    } catch { Write-Verbose 'Cannot read library list. Use Browse to select a game folder.' }
    $folders = @{EldenRing='ELDEN RING';Nightreign='ELDEN RING NIGHTREIGN'}
    foreach ($library in ($libraries | Select-Object -Unique)) {
        foreach ($key in $folders.Keys) {
            try {
                $dir = [IO.Path]::GetFullPath([IO.Path]::Combine($library,'steamapps','common',$folders[$key],'Game'))
                if (-not [IO.File]::Exists([IO.Path]::Combine($dir,'regulation.bin'))) { continue }
                $marker = if($key -eq 'EldenRing'){'DLC.bhd'}else{'nightreign.exe'}
                if (-not [IO.File]::Exists([IO.Path]::Combine($dir,$marker))) { continue }
                # Prefer the Steam library that still has a manifest for the game.
                $manifest = if($key -eq 'EldenRing'){'appmanifest_1245620.acf'}else{'appmanifest_2622380.acf'}
                if (-not $games[$key] -or [IO.File]::Exists([IO.Path]::Combine($library,'steamapps',$manifest))) {
                    $games[$key]=$dir
                }
            } catch { Write-Verbose 'Skipping an unavailable Steam library.' }
        }
    }
    return $games
}
Export-ModuleMember -Function Find-TarnishedGameFolders
