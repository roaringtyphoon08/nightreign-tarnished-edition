Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Assert-PlainPath([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    $cursor = $full
    while ($cursor) {
        if (Test-Path -LiteralPath $cursor) {
            $item = Get-Item -LiteralPath $cursor -Force
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw 'Linked files and directories are not supported.'
            }
        }
        $parent = [IO.Directory]::GetParent($cursor)
        if ($null -eq $parent) { break }
        $cursor = $parent.FullName
    }
    return $full
}

function Assert-RelativePath([string]$Relative) {
    if ([string]::IsNullOrWhiteSpace($Relative) -or $Relative.Contains('\') -or
        $Relative -match '[<>:"|?*\x00-\x1f]' -or $Relative.StartsWith('/')) {
        throw 'Invalid relative payload path.'
    }
    foreach ($part in $Relative.Split('/')) {
        if (-not $part -or $part -in @('.', '..') -or $part -match '[. ]$' -or
            $part -match '^(?i:CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])(?:\.|$)') {
            throw 'Invalid Windows payload filename.'
        }
    }
}

function Resolve-ChildFile([string]$Root, [string]$Relative) {
    Assert-RelativePath $Relative
    $base = (Assert-PlainPath $Root).TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
    $full = Assert-PlainPath (Join-Path $base $Relative)
    if (-not $full.StartsWith($base, [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Payload path leaves its directory.'
    }
    return $full
}

function Test-SourcePackage([string]$Release) {
    $marker = Resolve-ChildFile $Release 'release-ready.json'
    $manifest = Resolve-ChildFile $Release 'payload-manifest.json'
    if (-not (Test-Path -LiteralPath $marker -PathType Leaf) -or
        -not (Test-Path -LiteralPath $manifest -PathType Leaf)) { return $false }
    $ready = Get-Content -LiteralPath $marker -Raw | ConvertFrom-Json
    if ($ready.status -cne 'verified' -or $ready.manifestSha256 -cne '857e0dea096b0cd65072a4bfa0804c1303872dda299a4eb66eb72a080a9268ac' -or
        $ready.manifestSha256 -cne (Get-FileHash -LiteralPath $manifest).Hash.ToLowerInvariant()) { return $false }
    return $ready.version -ceq (Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json).version
}

function Read-InstallManifest([string]$Path) {
    $file = Get-Item -LiteralPath (Assert-PlainPath $Path)
    if ($file.Length -gt 4MB) { throw 'Installer manifest exceeds the size limit.' }
    $m = Get-Content -LiteralPath $file.FullName -Raw | ConvertFrom-Json
    if ($m.schemaVersion -ne 1 -or $m.version -notmatch '^\d+\.\d+\.\d+(?:-[a-z0-9-]+)?$') {
        throw 'Unsupported installer manifest.'
    }
    if ($m.catalog -ne 'armor004-loadout015') { throw 'Unsupported item catalog.' }
    if ($m.compatibility -ne 'tested-with-sote') { throw 'Unsupported content configuration.' }
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    if (@($m.files).Count -eq 0) { throw 'Installer payload is empty.' }
    foreach ($entry in $m.files) {
        Assert-RelativePath $entry.path
        if (-not $seen.Add($entry.path) -or $entry.sha256 -notmatch '^[a-f0-9]{64}$' -or
            $entry.size -lt 0 -or $entry.size -gt 2GB) { throw 'Invalid payload inventory.' }
        if ($entry.path -notmatch '^(mod/|natives/|loader/|chr-preview\.me3$|README\.txt$|Launch\.(ps1|cmd)$|licenses/|SteamFolders\.psm1$|ui/Tarnished\.exe$)' -or
            $entry.path -match '(?i)(^|/)(profiles|logs|local|research|\.git)(/|$)|\.(sl2|bak|co2|nr2|log|pdb|dmp)$') {
            throw 'File is outside the functional payload allowlist.'
        }
    }
    foreach ($game in @('eldenRing', 'nightreign')) {
        if (@($m.sources.$game).Count -eq 0) { throw 'Supported source fingerprint is missing.' }
        foreach ($entry in $m.sources.$game) {
            Assert-RelativePath $entry.path
            if ($entry.sha256 -notmatch '^[a-f0-9]{64}$' -or $entry.size -le 0) {
                throw 'Invalid source fingerprint.'
            }
        }
    }
    if ($m.PSObject.Properties['additionalEldenRingBuilds']) {
        foreach ($build in $m.additionalEldenRingBuilds) {
            if (@($build.sources).Count -ne @($m.sources.eldenRing).Count -or
                (Compare-Object @($build.sources.path) @($m.sources.eldenRing.path))) {
                throw 'Incomplete alternate game inventory.'
            }
            foreach ($entry in $build.sources) {
                Assert-RelativePath $entry.path
                if ($entry.sha256 -notmatch '^[a-f0-9]{64}$' -or $entry.size -le 0) {
                    throw 'Invalid alternate source fingerprint.'
                }
            }
        }
    }
    return $m
}

function Test-Inventory([string]$Root, $Entries) {
    foreach ($entry in $Entries) {
        $path = Resolve-ChildFile $Root $entry.path
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Required file is missing: $($entry.path)" }
        $file = Get-Item -LiteralPath $path -Force
        if ($file.Length -ne $entry.size -or
            (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() -cne $entry.sha256) {
            throw "File does not match the supported version: $($entry.path)"
        }
    }
}

function Test-GameSources($Manifest, [string]$EldenRing, [string]$Nightreign) {
    Test-Inventory $Nightreign $Manifest.sources.nightreign
    $checkSizes = $null -ne $Manifest.PSObject.Properties['archiveSizes']
    $primary = @{sources=$Manifest.sources.eldenRing}
    if ($checkSizes) { $primary.archiveSizes = $Manifest.archiveSizes.eldenRing }
    $builds = @($primary)
    if ($null -ne $Manifest.PSObject.Properties['additionalEldenRingBuilds']) {
        $builds += @($Manifest.additionalEldenRingBuilds)
    }
    $failures = @()
    foreach ($build in $builds) {
        try {
            if (@($build.sources).Count -eq 0 -or
                (Compare-Object @($primary.sources.path) @($build.sources.path))) {
                throw 'Incomplete Elden Ring source list.'
            }
            Test-Inventory $EldenRing $build.sources
            if ($checkSizes) {
                if (Compare-Object @($primary.archiveSizes.path) @($build.archiveSizes.path)) {
                    throw 'Incomplete Elden Ring archive list.'
                }
                Test-ArchiveSizes $EldenRing $build.archiveSizes
            }
            return
        } catch { $failures += $_.Exception.Message }
    }
    throw ('Elden Ring does not match a supported build. ' + (($failures | Select-Object -Unique) -join ' '))
}

function Test-ArchiveSizes([string]$Root, $Entries) {
    foreach ($archive in $Entries) {
        $file = Resolve-ChildFile $Root $archive.path
        if (-not (Test-Path -LiteralPath $file -PathType Leaf) -or
            (Get-Item -LiteralPath $file).Length -ne $archive.size) {
            throw "Game archive missing or incomplete: $($archive.path)"
        }
    }
}

function Test-SupportedGames([string]$EldenRing, [string]$Nightreign, [string]$SupportPath) {
    $path = Assert-PlainPath $SupportPath
    if ((Get-Item -LiteralPath $path).Length -gt 1MB) { throw 'Invalid supported-game manifest.' }
    $support = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
    if ($support.schemaVersion -ne 1 -or $support.compatibility -ne 'tested-with-sote') {
        throw 'Unsupported game compatibility manifest.'
    }
    Test-GameSources $support $EldenRing $Nightreign
    Test-ArchiveSizes $Nightreign $support.archiveSizes.nightreign
    # Archive sizes plus header fingerprints are preflight, not validation of all
    # payload bytes or proof of DLC ownership. The generator must verify inputs.
    return $support
}

function Install-PreparedPayload {
    # A prepared payload is generated locally from owned games. This function never
    # downloads, executes a recipe, touches game files, or accesses player saves.
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$Payload,
          [Parameter(Mandatory)][string]$ManifestPath,
          [Parameter(Mandatory)][string]$Destination,
          [Parameter(Mandatory)][string]$EldenRing,
          [Parameter(Mandatory)][string]$Nightreign,
          [string]$LauncherPayload, [string]$PreparedOverrides)
    if (Get-Process -Name nightreign -ErrorAction SilentlyContinue) { throw 'Save and quit Nightreign before installing.' }
    $m = Read-InstallManifest $ManifestPath
    $payloadRoot = Assert-PlainPath $Payload
    $runtimeRoot = if ($LauncherPayload) { Assert-PlainPath $LauncherPayload } else { $payloadRoot }
    $target = Assert-PlainPath $Destination
    if (Test-Path -LiteralPath $target) { throw 'Choose a new installation folder; existing installations are preserved.' }
    foreach ($protected in @($payloadRoot, $runtimeRoot, $EldenRing, $Nightreign,
            [Environment]::GetFolderPath('ApplicationData'))) {
        $root = (Assert-PlainPath $protected).TrimEnd('\', '/')
        if ($target.Equals($root, [StringComparison]::OrdinalIgnoreCase) -or
            $target.StartsWith($root + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Install outside the game, source payload, and player-data folders.'
        }
    }
    Test-GameSources $m $EldenRing $Nightreign
    if ($m.PSObject.Properties['archiveSizes']) { Test-ArchiveSizes $Nightreign $m.archiveSizes.nightreign }
    $assets = @($m.files | Where-Object { $_.path -match '^(mod|natives)/' })
    $runtime = @($m.files | Where-Object { $_.path -notmatch '^(mod|natives)/' })
    $replacements = @()
    if ($PreparedOverrides) {
        $PreparedOverrides = Assert-PlainPath $PreparedOverrides
        $replacements = @($m.preparedOverrides)
        $selected = @($assets | Where-Object { $_.path -cin $replacements })
        if ($selected.Count -ne $replacements.Count) { throw 'Invalid prepared inventory.' }
        Test-Inventory $PreparedOverrides $selected
    }
    Test-Inventory $payloadRoot @($assets | Where-Object { $_.path -cnotin $replacements })
    Test-Inventory $runtimeRoot $runtime
    $total = ($m.files | Measure-Object -Property size -Sum).Sum
    $drive = [IO.DriveInfo]::new([IO.Path]::GetPathRoot($target))
    if ($drive.AvailableFreeSpace -lt ($total + 256MB)) { throw 'Not enough free space for a verified installation.' }
    $parent = [IO.Path]::GetDirectoryName($target)
    $null = Assert-PlainPath $parent
    if (-not (Test-Path -LiteralPath $parent -PathType Container)) { throw 'Choose an existing parent folder.' }
    $stage = Join-Path $parent ('.tarnished-stage-' + [Guid]::NewGuid().ToString('N'))
    $null = New-Item -ItemType Directory -Path $stage
    try {
        foreach ($entry in $m.files) {
            $sourceRoot = if ($entry.path -cin $replacements) { $PreparedOverrides } elseif ($entry.path -match '^(mod|natives)/') { $payloadRoot } else { $runtimeRoot }
            $source = Resolve-ChildFile $sourceRoot $entry.path
            $dest = Resolve-ChildFile $stage $entry.path
            $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest))
            [IO.File]::Copy($source, $dest, $false)
        }
        Test-Inventory $stage $m.files
        # Local receipts need the checked Nightreign folder and its exact hashes.
        # The launcher never receives the source payload or player information.
        $receipt = @{ schemaVersion = 1; version = $m.version; catalog = $m.catalog; files = $m.files
            nightreign = @{ path = (Assert-PlainPath $Nightreign); files = $m.sources.nightreign } }
        $receipt | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $stage 'install-receipt.json') -Encoding UTF8
        if (Get-Process nightreign -ErrorAction SilentlyContinue) { throw 'Nightreign opened during installation.' }
        $null = Assert-PlainPath $stage
        $null = Assert-PlainPath $target
        [IO.Directory]::Move($stage, $target)
        return $target
    } catch {
        # No recursive cleanup against user-controlled paths. A failed staging
        # folder is left for inspection; the prior install is never changed.
        throw 'Installation did not complete. The previous installation and saves were preserved. A temporary staging folder may remain.'
    }
}

function Uninstall-PreparedPayload {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$Installation)
    if (Get-Process -Name nightreign -ErrorAction SilentlyContinue) { throw 'Save and quit Nightreign before uninstalling.' }
    $root = Assert-PlainPath $Installation
    if ($root.TrimEnd('\','/') -eq [IO.Path]::GetPathRoot($root).TrimEnd('\','/')) { throw 'Invalid installation root.' }
    $receiptPath = Resolve-ChildFile $root 'install-receipt.json'
    if (-not (Test-Path -LiteralPath $receiptPath -PathType Leaf) -or (Get-Item -LiteralPath $receiptPath).Length -gt 4MB) {
        throw 'Installation receipt missing or too large.'
    }
    $receipt = Get-Content -LiteralPath $receiptPath -Raw | ConvertFrom-Json
    if ($receipt.schemaVersion -ne 1 -or $receipt.catalog -ne 'armor004-loadout015') { throw 'Unknown installation receipt.' }
    $paths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $remove = [Collections.Generic.List[string]]::new()
    $kept = 0
    # Validate the entire receipt before deleting any entry. Only exact, unchanged
    # installer-owned files qualify. Never enumerate a user directory for deletion.
    foreach ($entry in $receipt.files) {
        $file = Resolve-ChildFile $root $entry.path
        if (-not $paths.Add($file) -or $entry.sha256 -notmatch '^[a-f0-9]{64}$' -or
            $entry.path -notmatch '^(mod/|natives/|loader/|chr-preview\.me3$|README\.txt$|Launch\.(ps1|cmd)$|licenses/|SteamFolders\.psm1$|ui/Tarnished\.exe$)' -or
            $entry.path -match '(?i)(^|/)(profiles|logs|local|research|\.git)(/|$)|\.(sl2|bak|co2|nr2|log|pdb|dmp)$') {
            throw 'Invalid installation receipt entry.'
        }
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { continue }
        if ((Get-Item -LiteralPath $file).Length -eq $entry.size -and
            (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant() -ceq $entry.sha256) {
            $remove.Add($file)
        } else { $kept++ }
    }
    foreach ($file in $remove) {
        $null = Assert-PlainPath $file
        Remove-Item -LiteralPath $file -Force
    }
    # Leave folders, unknown files, modified files and the receipt for inspection.
    # Saves and account directories are never consulted or modified here.
    return [pscustomobject]@{ removedFiles = $remove.Count; modifiedFilesPreserved = $kept }
}

Export-ModuleMember -Function Test-SourcePackage, Assert-PlainPath, Resolve-ChildFile, Read-InstallManifest, Test-Inventory, Test-GameSources, Test-SupportedGames, Install-PreparedPayload, Uninstall-PreparedPayload
