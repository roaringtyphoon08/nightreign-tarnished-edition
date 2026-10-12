param([Parameter(Mandatory=$true)][string]$Installation)
$ErrorActionPreference='Stop'
Import-Module (Join-Path $PSScriptRoot 'Installer.Core.psm1') -Force
Uninstall-PreparedPayload -Installation $Installation
