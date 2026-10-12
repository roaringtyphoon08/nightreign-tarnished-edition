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

function Resolve-ChildFile([string]$Root, [string]$Relative) {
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
    $base = (Assert-PlainPath $Root).TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
    $full = Assert-PlainPath (Join-Path $base $Relative)
    if (-not $full.StartsWith($base, [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Payload path leaves its directory.'
    }
    return $full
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
        $null = Resolve-ChildFile $file.DirectoryName $entry.path
        if (-not $seen.Add($entry.path) -or $entry.sha256 -notmatch '^[a-f0-9]{64}$' -or
            $entry.size -lt 0 -or $entry.size -gt 2GB) { throw 'Invalid payload inventory.' }
        if ($entry.path -notmatch '^(mod/|natives/|loader/|chr-preview\.me3$|README\.txt$|Launch\.(ps1|cmd)$|licenses/)' -or
            $entry.path -match '(?i)(^|/)(profiles|logs|local|research|\.git)(/|$)|\.(sl2|bak|co2|nr2|log|pdb|dmp)$') {
            throw 'File is outside the functional payload allowlist.'
        }
    }
    foreach ($game in @('eldenRing', 'nightreign')) {
        if (@($m.sources.$game).Count -eq 0) { throw 'Supported source fingerprint is missing.' }
        foreach ($entry in $m.sources.$game) {
            $null = Resolve-ChildFile $file.DirectoryName $entry.path
            if ($entry.sha256 -notmatch '^[a-f0-9]{64}$' -or $entry.size -le 0) {
                throw 'Invalid source fingerprint.'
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
    # ER supplies data only. Validate its consumed tables/layout, not unrelated code.
    $exe = Resolve-ChildFile $EldenRing 'eldenring.exe'
    $contract = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'supported-games.json') -Raw | ConvertFrom-Json
    $stream = [IO.File]::OpenRead($exe)
    $hasher = [Security.Cryptography.SHA256]::Create()
    try {
        foreach ($region in $contract.eldenRingExecutableRegions) {
            if ($region.offset -lt 0 -or $region.size -le 0 -or $region.size -gt 65536 -or
                $stream.Length -lt ($region.offset + $region.size)) { throw 'Unsupported Elden Ring executable layout.' }
            $null = $stream.Seek($region.offset, [IO.SeekOrigin]::Begin)
            $buffer = New-Object byte[] $region.size
            $read = 0
            while ($read -lt $buffer.Length) {
                $count = $stream.Read($buffer, $read, $buffer.Length - $read)
                if ($count -eq 0) { throw 'Truncated Elden Ring facial data.' }
                $read += $count
            }
            $digest = [BitConverter]::ToString($hasher.ComputeHash($buffer)).Replace('-', '').ToLowerInvariant()
            if ($digest -cne $region.sha256) { throw "Unsupported Elden Ring facial data/layout: $($region.name)" }
        }
    } finally { $hasher.Dispose(); $stream.Dispose() }
    Test-Inventory $EldenRing @($Manifest.sources.eldenRing | Where-Object { $_.path -cne 'eldenring.exe' })
    Test-Inventory $Nightreign $Manifest.sources.nightreign
}

function Test-SupportedGames([string]$EldenRing, [string]$Nightreign, [string]$SupportPath) {
    $path = Assert-PlainPath $SupportPath
    if ((Get-Item -LiteralPath $path).Length -gt 1MB) { throw 'Invalid supported-game manifest.' }
    $support = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
    if ($support.schemaVersion -ne 1 -or $support.compatibility -ne 'tested-with-sote') {
        throw 'Unsupported game compatibility manifest.'
    }
    Test-GameSources $support $EldenRing $Nightreign
    foreach ($game in @('eldenRing','nightreign')) {
        $root = if ($game -eq 'eldenRing') { $EldenRing } else { $Nightreign }
        foreach ($archive in $support.archiveSizes.$game) {
            $file = Resolve-ChildFile $root $archive.path
            if (-not (Test-Path -LiteralPath $file -PathType Leaf) -or
                (Get-Item -LiteralPath $file).Length -ne $archive.size) {
                throw "Game archive missing or incomplete: $($archive.path)"
            }
        }
    }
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
          [Parameter(Mandatory)][string]$Nightreign)
    if (Get-Process -Name nightreign -ErrorAction SilentlyContinue) { throw 'Save and quit Nightreign before installing.' }
    $m = Read-InstallManifest $ManifestPath
    $payloadRoot = Assert-PlainPath $Payload
    $target = Assert-PlainPath $Destination
    if (Test-Path -LiteralPath $target) { throw 'Choose a new installation folder; existing installations are preserved.' }
    foreach ($protected in @($payloadRoot, $EldenRing, $Nightreign,
            [Environment]::GetFolderPath('ApplicationData'))) {
        $root = (Assert-PlainPath $protected).TrimEnd('\', '/')
        if ($target.Equals($root, [StringComparison]::OrdinalIgnoreCase) -or
            $target.StartsWith($root + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Install outside the game, source payload, and player-data folders.'
        }
    }
    Test-GameSources $m $EldenRing $Nightreign
    Test-Inventory $payloadRoot $m.files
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
            $source = Resolve-ChildFile $payloadRoot $entry.path
            $dest = Resolve-ChildFile $stage $entry.path
            $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dest))
            [IO.File]::Copy($source, $dest, $false)
        }
        Test-Inventory $stage $m.files
        # A local receipt contains only the installed relative inventory. Do not
        # copy source paths, account selectors, logs or the development manifest.
        $receipt = @{ schemaVersion = 1; version = $m.version; catalog = $m.catalog; files = $m.files }
        $receipt | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $stage 'install-receipt.json') -Encoding UTF8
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
            $entry.path -notmatch '^(mod/|natives/|loader/|chr-preview\.me3$|README\.txt$|Launch\.(ps1|cmd)$|licenses/)' -or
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

Export-ModuleMember -Function Assert-PlainPath, Resolve-ChildFile, Read-InstallManifest, Test-Inventory, Test-GameSources, Test-SupportedGames, Install-PreparedPayload, Uninstall-PreparedPayload
