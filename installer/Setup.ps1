[CmdletBinding()]
param([switch]$CheckOnly,[string]$EldenRing,[string]$Nightreign,[string]$Destination)
$ErrorActionPreference='Stop'
Import-Module (Join-Path $PSScriptRoot 'Installer.Core.psm1') -Force
$release=Split-Path $PSScriptRoot -Parent
function Release-Ready { Test-SourcePackage $release }
function Check-Prerequisites([string]$ER,[string]$NR){
    $script:preflightPassed=$false
    if(-not $ER -or -not $NR){'Select the Game folder for both games.';return}
    try{$null=Test-SupportedGames $ER $NR (Join-Path $PSScriptRoot 'supported-games.json');$script:preflightPassed=$true;'Supported game files found.'}
    catch{$_.Exception.Message}
    'Developed with Shadow of the Erdtree installed. Use the supported game versions. Offline single-player only.'
    if(-not(Release-Ready)){'Installer package check failed. Installation remains disabled.'}
}
if(-not $EldenRing -or -not $Nightreign){
    Import-Module (Join-Path $PSScriptRoot 'SteamFolders.psm1') -Force
    $detected=Find-TarnishedGameFolders
    if(-not $EldenRing){$EldenRing=$detected.EldenRing}
    if(-not $Nightreign){$Nightreign=$detected.Nightreign}
}
if($CheckOnly){Check-Prerequisites $EldenRing $Nightreign;if($script:preflightPassed){exit 0}else{exit 1}}
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[Windows.Forms.Application]::EnableVisualStyles()
$form=[Windows.Forms.Form]::new();$form.Text='Tarnished 0.4.0 Setup';$form.ClientSize=[Drawing.Size]::new(740,570)
$form.StartPosition='CenterScreen';$form.FormBorderStyle='FixedDialog';$form.MaximizeBox=$false;$form.Font=[Drawing.Font]::new('Segoe UI',10)
$intro=[Windows.Forms.Label]::new();$intro.Text='Reconstruct Tarnished from both installed games. Games, saves and existing installations are preserved.';$intro.SetBounds(20,15,700,48);$form.Controls.Add($intro)
$boxes=@()
$defaultDestination=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Tarnished-0.4.0'
if($Destination){$defaultDestination=$Destination}
foreach($i in 0..2){
    $caption=[Windows.Forms.Label]::new();$caption.Text=@('Elden Ring Game folder','Nightreign Game folder','New mod installation folder')[$i];$caption.SetBounds(20,(70+$i*72),620,24)
    $box=[Windows.Forms.TextBox]::new();$box.Text=@($EldenRing,$Nightreign,$defaultDestination)[$i];$box.SetBounds(20,(95+$i*72),590,28)
    $browse=[Windows.Forms.Button]::new();$browse.Text='Browse';$browse.SetBounds(620,(93+$i*72),100,30);$browse.Tag=$box
    if($i -eq 2){$browse.Name='DestinationParent'}
    $browse.Add_Click({
        $dialog=[Windows.Forms.FolderBrowserDialog]::new();$dialog.ShowNewFolderButton=$false
        $dialog.Description=if($this.Name -eq 'DestinationParent'){'Choose the parent folder for a new Tarnished installation'}else{'Choose the game folder'}
        if($dialog.ShowDialog() -eq 'OK'){
            $this.Tag.Text=if($this.Name -eq 'DestinationParent'){Join-Path $dialog.SelectedPath 'Tarnished-0.4.0'}else{$dialog.SelectedPath}
        }
        $dialog.Dispose()
    })
    $form.Controls.AddRange(@($caption,$box,$browse));$boxes+=$box
}
$previous=[Windows.Forms.TextBox]::new()
$previous.SetBounds(20,310,590,28)
$caption=[Windows.Forms.Label]::new()
$caption.Text='Previous Tarnished folder (optional, reuses verified assets for updates)'
$caption.SetBounds(20,284,700,24)
$pick=[Windows.Forms.Button]::new()
$pick.Text='Browse'
$pick.SetBounds(620,308,100,30)
$pick.Add_Click({
    $dialog=[Windows.Forms.FolderBrowserDialog]::new()
    try{
        $dialog.ShowNewFolderButton=$false
        $dialog.Description='Select the installed folder that contains Launch.cmd'
        if($dialog.ShowDialog() -eq 'OK'){$previous.Text=$dialog.SelectedPath}
    }finally{$dialog.Dispose()}
})
$lastInstall=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Tarnished\last-install.txt'
if(Test-Path -LiteralPath $lastInstall -PathType Leaf){
    try{
        $null=Assert-PlainPath $lastInstall
        if((Get-Item -LiteralPath $lastInstall).Length -lt 2048){
            $prior=[IO.File]::ReadAllText($lastInstall).Trim()
            if($prior -match '^[A-Za-z]:[\\/]' -and (Test-Path -LiteralPath (Join-Path $prior 'install-receipt.json') -PathType Leaf)){$previous.Text=$prior}
        }
    }catch{}
}
foreach($old in 'Tarnished-0.3.9','Tarnished-0.3.8'){
    if($previous.Text){break}
    $prior=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) $old
    if(Test-Path -LiteralPath (Join-Path $prior 'install-receipt.json') -PathType Leaf){$previous.Text=$prior}
}
$form.Controls.AddRange(@($caption,$previous,$pick))
$output=[Windows.Forms.TextBox]::new();$output.Multiline=$true;$output.ReadOnly=$true;$output.ScrollBars='Vertical';$output.SetBounds(20,350,700,135)
$output.Text='Check the game folders found in Steam or use Browse. Choose a new mod folder. Setup needs approximately 14 GiB free while generating the installation.'
$check=[Windows.Forms.Button]::new();$check.Text='Check folders';$check.SetBounds(460,525,125,32)
$install=[Windows.Forms.Button]::new();$install.Text='Install';$install.SetBounds(595,525,125,32);$install.Enabled=Release-Ready
$check.Add_Click({$output.Text=(Check-Prerequisites $boxes[0].Text $boxes[1].Text)-join [Environment]::NewLine})
$status=[Windows.Forms.Label]::new();$status.SetBounds(20,490,700,25);$status.Text=if(Release-Ready){'Ready'}else{'Check the extracted files. Installation is disabled.'}
$form.Controls.Add($status)
$script:started=$null
$script:job=$null
$timer=[Windows.Forms.Timer]::new();$timer.Interval=300
$timer.Add_Tick({
    if($null -eq $script:job){return}
    $elapsed=[DateTime]::Now-$script:started
    $status.Text=('Installing - elapsed {0:00}:{1:00}. Large asset batches may take several minutes.' -f [int][Math]::Floor($elapsed.TotalMinutes),$elapsed.Seconds)
    Receive-Job $script:job -ErrorAction Continue 2>&1|ForEach-Object{$output.AppendText([string]$_+[Environment]::NewLine)}
    if($script:job.State -in @('Completed','Failed','Stopped')){
        $status.Text=if($script:job.State -eq 'Completed'){'Installation complete'}else{'Installation stopped - see output and logs'}
        $timer.Stop();$form.ControlBox=$true;$check.Enabled=$true;$install.Enabled=Release-Ready
        if($script:job.State -eq 'Completed'){
            $output.AppendText("Launch offline from $script:installedFolder\Launch.cmd"+[Environment]::NewLine)
        }
        if($script:job.State -ne 'Completed'){$output.AppendText('Installation stopped. Existing installations and saves were preserved.'+[Environment]::NewLine)}
        Remove-Job $script:job;$script:job=$null
    }
})
$install.Add_Click({
    try{
        $script:started=[DateTime]::Now;$status.Text='Starting installation...'
        $output.Clear();$check.Enabled=$false;$install.Enabled=$false;$form.ControlBox=$false
        $script:installedFolder=$boxes[2].Text
        $script:job=Start-Job -ArgumentList $PSScriptRoot,$boxes[0].Text,$boxes[1].Text,$boxes[2].Text,$previous.Text -ScriptBlock {
            param($scripts,$er,$nr,$destination,$previousFolder)
            $ErrorActionPreference='Stop'
            Import-Module (Join-Path $scripts 'Install.FromGames.psm1') -Force
            Install-FromGames -EldenRing $er -Nightreign $nr -Destination $destination -Previous $previousFolder -Remember
        }
        $timer.Start()
    }catch{$output.Text=$_.Exception.Message;$check.Enabled=$true;$install.Enabled=Release-Ready;$form.ControlBox=$true}
})
$form.Controls.AddRange(@($output,$check,$install));$null=$form.ShowDialog();$timer.Dispose();$form.Dispose()
