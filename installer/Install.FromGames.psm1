Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
Import-Module (Join-Path $PSScriptRoot 'Installer.Core.psm1') -Force
function Invoke-ReconstructionProcess {
    param([string]$Python, [string[]]$Arguments, [string]$LogBase)
    # Native stderr must bypass PowerShell's error stream (especially PS 5.1 jobs).
    $stdout = $LogBase + '.stdout.log'
    $stderr = $LogBase + '.stderr.log'
    foreach ($path in @($stdout,$stderr)) {
        $null = Assert-PlainPath $path
        if (Test-Path -LiteralPath $path) { throw 'Diagnostic log already exists.' }
    }
    $quoted = @($Arguments | ForEach-Object {
        '"' + ([regex]::Replace([regex]::Replace($_, '(\\*)"', '$1$1\"'), '(\\+)$', '$1$1')) + '"'
    })
    Write-Output "Reconstruction logs: $stdout and $stderr"
    try {
        $info = New-Object Diagnostics.ProcessStartInfo
        $info.WorkingDirectory = (Split-Path $PSScriptRoot -Parent)
        $info.FileName = $Python
        $info.Arguments = $quoted -join ' '
        $info.UseShellExecute = $false
        $info.CreateNoWindow = $true
        $info.RedirectStandardOutput = $true
        $info.RedirectStandardError = $true
        $info.RedirectStandardInput = $true
        $process = New-Object Diagnostics.Process
        $process.StartInfo = $info
        $outFile = [IO.StreamWriter]::new($stdout, $false, [Text.UTF8Encoding]::new($false))
        try {
            $errFile = [IO.StreamWriter]::new($stderr, $false, [Text.UTF8Encoding]::new($false))
            try {
                $outFile.AutoFlush = $true; $errFile.AutoFlush = $true
                $null = $process.Start()
                $process.StandardInput.Close()
                $outTask = $process.StandardOutput.ReadLineAsync()
                $errTask = $process.StandardError.ReadLineAsync()
                while ($null -ne $outTask -or $null -ne $errTask -or -not $process.HasExited) {
                    if ($null -ne $outTask -and $outTask.IsCompleted) {
                        $line = $outTask.GetAwaiter().GetResult()
                        if ($null -eq $line) { $outTask = $null }
                        else { $outFile.WriteLine($line); Write-Output $line; $outTask = $process.StandardOutput.ReadLineAsync() }
                    }
                    if ($null -ne $errTask -and $errTask.IsCompleted) {
                        $line = $errTask.GetAwaiter().GetResult()
                        if ($null -eq $line) { $errTask = $null }
                        else { $errFile.WriteLine($line); Write-Output $line; $errTask = $process.StandardError.ReadLineAsync() }
                    }
                    Start-Sleep -Milliseconds 10
                }
                $process.WaitForExit()
                $exitCode = $process.ExitCode
            } finally { $errFile.Dispose() }
        } finally { $outFile.Dispose(); $process.Dispose() }
    } catch {
        throw "Unable to run asset reconstruction: $($_.Exception.Message). Logs: $stdout ; $stderr"
    }
    if ($exitCode -ne 0) {
        throw "Asset reconstruction failed (exit $exitCode). Full error: $stderr ; output: $stdout"
    }
}
function Complete-GeneratedInstallation {
    param([string]$Stage,[string]$Destination,[string]$Release,[string]$Nightreign,[switch]$Remember)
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
    if(Get-Process nightreign -ErrorAction SilentlyContinue){throw 'Close Nightreign before installation.'}
    [IO.Directory]::Move($stage,$target)
    if(-not $Remember){Write-Output "Installed and verified: $target";return}
    try{
        $prefs=Assert-PlainPath (Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Tarnished')
        $null=[IO.Directory]::CreateDirectory($prefs)
        $last=Assert-PlainPath (Join-Path $prefs 'last-install.txt')
        $temp=Join-Path $prefs ([Guid]::NewGuid().ToString('N')+'.tmp')
        [IO.File]::WriteAllText($temp,$target)
        if([IO.File]::Exists($last)){[IO.File]::Replace($temp,$last,$temp+'.previous');[IO.File]::Delete($temp+'.previous')}
        else{[IO.File]::Move($temp,$last)}
    }catch{Write-Output 'Next time, select this folder manually to reuse its assets.'}
    Write-Output "Installed and verified: $target" 
}
function Install-FromGames {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string]$EldenRing,[Parameter(Mandatory)][string]$Nightreign,[Parameter(Mandatory)][string]$Destination,[string]$Previous,[switch]$Remember)
    if(Get-Process nightreign -ErrorAction SilentlyContinue){throw 'Save and quit Nightreign before installing.'}
    $release=Split-Path $PSScriptRoot -Parent
    if(-not (Test-SourcePackage $release)){throw 'Release validation is incomplete.'}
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
    Write-Output "Diagnostic staging: $stage"
    $arguments=@('-u','-B',(Join-Path $PSScriptRoot 'reconstruct.py'),'--elden-ring',$EldenRing,'--nightreign',$Nightreign,'--output',$stage,'--toolchain',(Join-Path $release 'toolchain.json'))
    if($Previous){
        $prior=Assert-PlainPath $Previous
        if($target.StartsWith($prior.TrimEnd('\')+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Choose a new destination outside the previous installation.'}
        $arguments+=@('--previous',$prior)
    }
    Invoke-ReconstructionProcess -Python $python -Arguments $arguments -LogBase $stage
    Write-Output 'Final verification and installation...'
    Complete-GeneratedInstallation -Stage $stage -Destination $target -Release $release -Nightreign $Nightreign -Remember:$Remember
}
Export-ModuleMember -Function Install-FromGames
