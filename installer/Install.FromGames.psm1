Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
Import-Module (Join-Path $PSScriptRoot 'Installer.Core.psm1') -Force
function Complete-GeneratedInstallation {
    param([string]$Stage,[string]$Destination,[string]$Release,[string]$Nightreign)
    $stage=Assert-PlainPath $Stage
    $target=Assert-PlainPath $Destination
    if(-not(Test-Path -LiteralPath $stage -PathType Container) -or (Test-Path -LiteralPath $target)){throw 'Finalization requires generated staging and a fresh destination.'}
    if([IO.Path]::GetDirectoryName($stage) -ne [IO.Path]::GetDirectoryName($target)){throw 'Staging must be beside the destination for atomic finalization.'}
    $manifest=Read-InstallManifest (Join-Path $Release 'payload-manifest.json')
    $game=Assert-PlainPath $Nightreign
    Test-Inventory $game $manifest.sources.nightreign
    $static=@($manifest.files|Where-Object {$_.path -notmatch '^mod/' -and $_.path -notmatch '^natives/(appearance-reference\.bin|(face|brow|lash)-runtime-data\.bin|(faces|styles)/)'})
    Test-Inventory (Join-Path $Release 'payload') $static
    foreach($row in $static){
        $source=Resolve-ChildFile (Join-Path $Release 'payload') $row.path
        $dest=Resolve-ChildFile $stage $row.path
        $null=[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest));[IO.File]::Copy($source,$dest,$false)
    }
    Test-Inventory $stage $manifest.files
    $allowed=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($row in $manifest.files){$null=$allowed.Add($row.path)}
    foreach($entry in Get-ChildItem -LiteralPath $stage -Recurse -Force){
        $full=Assert-PlainPath $entry.FullName
        if(-not $entry.PSIsContainer){
            $relative=$full.Substring($stage.Length+1).Replace('\','/')
            if(-not $relative.StartsWith('_work/') -and -not $allowed.Contains($relative)){throw 'Unexpected generated file; installation was not activated.'}
        }
    }
    $scratch=Assert-PlainPath (Join-Path $stage '_work')
    if([IO.Path]::GetDirectoryName($scratch) -ne $stage -or [IO.Path]::GetFileName($scratch) -ne '_work'){throw 'Unexpected scratch directory'}
    foreach($entry in Get-ChildItem -LiteralPath $scratch -Recurse -Force){$null=Assert-PlainPath $entry.FullName}
    Remove-Item -LiteralPath $scratch -Recurse -Force
    $receipt=@{schemaVersion=1;version=$manifest.version;catalog=$manifest.catalog;files=$manifest.files;nightreign=@{path=$game;files=$manifest.sources.nightreign}}
    $receipt|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $stage 'install-receipt.json') -Encoding UTF8
    $null=Assert-PlainPath $stage;$null=Assert-PlainPath $target
    [IO.Directory]::Move($stage,$target)
    Write-Output "Installed and verified: $target"
}
function Install-FromGames {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$EldenRing,[Parameter(Mandatory)][string]$Nightreign,[Parameter(Mandatory)][string]$Destination)
    if(Get-Process nightreign -ErrorAction SilentlyContinue){throw 'Save and quit Nightreign before installing.'}
    $release=Split-Path $PSScriptRoot -Parent
    $target=Assert-PlainPath $Destination
    if(Test-Path -LiteralPath $target){throw 'Choose a new installation folder. Existing installations are preserved.'}
    foreach($protected in @($release,$EldenRing,$Nightreign,[Environment]::GetFolderPath('ApplicationData'))){
        $root=(Assert-PlainPath $protected).TrimEnd('\','/')
        if($target.Equals($root,[StringComparison]::OrdinalIgnoreCase) -or $target.StartsWith($root+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or $root.StartsWith($target.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Choose a separate mod folder outside the games, installer and player data.'}
    }
    $parent=Assert-PlainPath ([IO.Path]::GetDirectoryName($target))
    if(-not(Test-Path -LiteralPath $parent -PathType Container)){throw 'Choose an existing parent folder.'}
    $null=Test-SupportedGames $EldenRing $Nightreign (Join-Path $PSScriptRoot 'supported-games.json')
    $manifest=Read-InstallManifest (Join-Path $release 'payload-manifest.json')
    $static=@($manifest.files|Where-Object {$_.path -notmatch '^mod/' -and $_.path -notmatch '^natives/(appearance-reference\.bin|(face|brow|lash)-runtime-data\.bin|(faces|styles)/)'})
    Test-Inventory (Join-Path $release 'payload') $static
    $python=Resolve-ChildFile $release 'support/python/python.exe'
    if(-not(Test-Path -LiteralPath $python -PathType Leaf)){throw 'Bundled installer runtime is missing.'}
    $stage=Join-Path $parent ('.tarnished-stage-'+[Guid]::NewGuid().ToString('N'))
    Write-Output 'Reconstructing assets from your original games. This can take several minutes.'
    & $python -B (Join-Path $PSScriptRoot 'reconstruct.py') --elden-ring $EldenRing --nightreign $Nightreign --output $stage --toolchain (Join-Path $release 'toolchain.json')
    if($LASTEXITCODE){throw "Asset generation stopped. Your games and existing saves are unchanged. Diagnostic staging remains at $stage"}
    Complete-GeneratedInstallation -Stage $stage -Destination $target -Release $release -Nightreign $Nightreign
}
Export-ModuleMember -Function Install-FromGames
