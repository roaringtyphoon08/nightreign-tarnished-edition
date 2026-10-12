param([string]$Output = 'managed-build')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$target=[IO.Path]::GetFullPath($Output)
if(Test-Path -LiteralPath $target){throw 'Choose a fresh build output directory.'}
foreach($project in @('Chr.Release','Chr.CreatorBodies','Chr.HairMask')){
    & dotnet build (Join-Path $PSScriptRoot "$project/$project.csproj") -c Release -o (Join-Path $target $project) -p:DebugType=None -p:DebugSymbols=false --nologo
    if($LASTEXITCODE){throw "Build failed: $project"}
}
Write-Output "Built all managed converters: $target"
