[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$Output, [string]$AppearanceReference, [string]$GeometryRoot)
$ErrorActionPreference='Stop'
$repo=Split-Path $PSScriptRoot -Parent
$destination=[IO.Path]::GetFullPath($Output,$repo)
if(Test-Path -LiteralPath $destination){throw 'Choose a fresh build output folder.'}
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(-not $vs){throw 'Visual Studio C++ x64 build tools are required for developers only.'}
& (Join-Path $vs 'Common7/Tools/Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
$config=Join-Path $PSScriptRoot 'ReleaseConfig'
$flags=@('/nologo','/std:c++17','/W4','/WX','/EHsc','/O2','/MT','/fp:strict',"/I$config",("/I"+(Join-Path $PSScriptRoot 'Chr.FaceRender')),("/I"+(Join-Path $PSScriptRoot 'Chr.AppearanceStore')))
$defines=@('PALETTE','STANDALONE','MAPPED_ARENA','GENERAL','BROWS','LASHES','HAIR_STYLES','STYLE_VARIANTS','BEARD_VARIANTS','EYES','APPEARANCE_VARIANTS','COSMETIC_VARIANTS','THUMBNAILS','THUMBNAIL_PROOF','WORLD','WORLD_FACIAL_POSE','EYE_SUBMISSION','WORLD_EYE_TRANSFORM')
$flags+=@($defines|ForEach-Object{"/DCHR_FACE_RENDER_$_"})
$q=if($PSVersionTable.PSVersion.Major -lt 7){'\"'}else{'"'}
$flags+=('/DCHR_FACEGEN_STYLE_REGISTRY_HEADER='+$q+'style_data_registry.h'+$q)
$flags+=@('/DCHR_WORLD_TORSO_CARRIER=6100100','/DCHR_WORLD_ARMS_CARRIER=6100200','/DCHR_WORLD_LEGS_CARRIER=6100300','/DCHR_WORLD_STARTER_WEAPONS','/DCHR_WORLD_HERO_STATS','/DCHR_WORLD_HERO_STATS_FLAGBASE=10008000','/DCHR_WORLD_ARMOR_MENU')
$sources=@('runtime','buffer_upload','position_patch','submission_scope','palette_selection','editor_lifecycle','mapped_arena','face_work_queue','face_evaluation','face_template_evaluation','thumbnail_batch','thumbnail_proof','world_lifecycle')|ForEach-Object{Join-Path $PSScriptRoot "Chr.FaceRender/$_.cpp"}
$sources+=@('runtime_data','facegen','brow_data','lash_data','style_data','face_template_data')|ForEach-Object{Join-Path $PSScriptRoot "Chr.FaceGen/$_.cpp"}
$sources+=Join-Path $PSScriptRoot 'Chr.AppearanceStore/appearance_store.cpp'
$sources+=@('save_controller','legacy_armor','hero_stats','starter_weapons','param_scan')|ForEach-Object{Join-Path $PSScriptRoot "Chr.WorldAppearance/$_.cpp"}
New-Item -ItemType Directory -Path $destination|Out-Null
Push-Location $destination
try {
    & cl.exe @flags /LD @sources /Fe:chr_face_render.dll /link /DYNAMICBASE /NXCOMPAT
    if($LASTEXITCODE){throw 'Renderer build failed.'}
    & cl.exe /nologo /std:c++17 /W4 /WX /EHsc /O2 /MT /LD (Join-Path $PSScriptRoot 'Chr.Hero11/hero11.cpp') (Join-Path $PSScriptRoot 'Chr.WorldAppearance/hero_stats.cpp') /Fe:chr_hero11.dll /link /DYNAMICBASE /NXCOMPAT
    if($LASTEXITCODE){throw 'Hero build failed.'}
    foreach($module in @(
        @{Name='chr_preview';Source='Chr.Preview/preview.cpp';Define='/DCHR_SELECTION_PROBE'},
        @{Name='chr_creator_load';Source='Chr.CreatorLoad/creator_load.cpp';Define="/I$config"},
        @{Name='chr_render_budget';Source='Chr.RenderBudget/runtime.cpp';Define="/I$config"},
        @{Name='chr_throw_trace';Source='Chr.ParamWatch/throwtrace.cpp';Define="/I$config"}
    )){
        & cl.exe /nologo /std:c++17 /W4 /WX /EHsc /O2 /MT /LD $module.Define (Join-Path $PSScriptRoot $module.Source) ("/Fe:"+$module.Name+'.dll') /link /DYNAMICBASE /NXCOMPAT
        if($LASTEXITCODE){throw ('Native module build failed: '+$module.Name)}
    }
    if($AppearanceReference){
        $reference=[IO.Path]::GetFullPath($AppearanceReference,$repo)
        if((Get-FileHash -LiteralPath $reference).Hash.ToLowerInvariant() -ne 'd077d4d730791992bccfe7919edf7999e2565065577e3ac2b1f8ea6d17a9d6ee'){throw 'Appearance reference differs; generate it from supported original game files.'}
        Copy-Item -LiteralPath $reference -Destination appearance-reference.bin
        if(-not $GeometryRoot){throw 'GeometryRoot must point to locally generated natives for runtime tests.'}
        $geometry=[IO.Path]::GetFullPath($GeometryRoot,$repo)
        $inventory=Get-Content (Join-Path $repo 'data/release-runtime-inputs-227.json') -Raw|ConvertFrom-Json
        foreach($row in $inventory.files){
            if($row.path -eq 'natives/appearance-reference.bin'){continue}
            $relative=$row.path.Substring(8);$source=Join-Path $geometry $relative
            if((Get-FileHash -LiteralPath $source).Hash.ToLowerInvariant() -ne $row.sha256){throw 'Generated geometry differs.'}
            $target=Join-Path $destination $relative
            New-Item -ItemType Directory -Force -Path (Split-Path $target -Parent)|Out-Null
            Copy-Item -LiteralPath $source -Destination $target
        }
        & cl.exe @flags /DCHR_FACE_RENDER_RUNTIME_TEST @sources /Fe:runtime-test.exe /link /DYNAMICBASE /NXCOMPAT
        if($LASTEXITCODE){throw 'Runtime checks failed to compile.'}
        & ./runtime-test.exe | Tee-Object runtime-test.log
        if($LASTEXITCODE){throw 'Runtime checks failed.'}
    }
} finally {Pop-Location}
Write-Output "Built release native components in $destination"
