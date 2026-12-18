# Shared, non-interactive game-data configuration. No game files are copied.
if (-not ('MajinDisc.Image' -as [type])) {Add-Type -Path (Join-Path $PSScriptRoot 'disc-image.cs')}
function Get-MajinGameDataPath {
    param([string]$ProjectRoot=(Split-Path $PSScriptRoot -Parent))
    $config=Join-Path $ProjectRoot 'private/game-data.json'
    if(Test-Path -LiteralPath $config){
        try {
            $saved=Get-Content -LiteralPath $config -Raw | ConvertFrom-Json
            if([string]::IsNullOrWhiteSpace([string]$saved.GameDataRoot)){throw 'Empty path'}
            return [string]$saved.GameDataRoot
        } catch {throw 'Game-data settings are unreadable. Run set-game-data.ps1 again.'}
    }
    return (Join-Path $ProjectRoot 'private/game-data')
}
function Resolve-MajinGameData {
    param([Parameter(Mandatory=$true)][string]$Path, [switch]$WithEdition)
    if(!(Test-Path -LiteralPath $Path -PathType Container)){throw 'Choose the extracted game folder, not an ISO or executable.'}
    $resolved=(Resolve-Path -LiteralPath $Path).ProviderPath
    $xex=Join-Path $resolved 'default.xex'
    if(!(Test-Path -LiteralPath $xex -PathType Leaf)){throw 'default.xex was not found in the selected folder.'}
    $hash=(Get-FileHash -LiteralPath $xex -Algorithm SHA256).Hash
    $edition=[MajinDisc.Image]::EditionForHash($hash)
    if(!$edition){
        throw 'This executable does not match the supported game build. Other revisions and modified executables are not supported yet.'
    }
    foreach($relative in @('finalizedXBox360/KB','finalizedXBox360/system')){
        $folder=Join-Path $resolved $relative
        if(!(Test-Path -LiteralPath $folder -PathType Container)){throw "Required game-data folder is missing: $relative"}
        if(!(Get-ChildItem -LiteralPath $folder -File -Recurse | Select-Object -First 1)){throw "Required game-data folder is empty: $relative"}
    }
    if ($WithEdition) {return [pscustomobject]@{Path=$resolved; Edition=$edition}}
    return $resolved
}

function Get-MajinEditionRuntime {
    param([Parameter(Mandatory=$true)][ValidateSet('PAL','USA')][string]$Edition,
          [ValidateSet('Debug','Release')][string]$Configuration='Release',
          [string]$ProjectRoot=(Split-Path $PSScriptRoot -Parent))
    $runtime=Join-Path $ProjectRoot 'private/runtime'
    $prototype='prototype'
    if ($Edition -eq 'USA') {
        $prototype='prototype-usa'
        $runtime=Join-Path $runtime 'usa'
    }
    $build=Join-Path $ProjectRoot ($prototype+'/out/build/win-amd64-'+$Configuration.ToLowerInvariant())
    $supports60=$true
    if ($Edition -eq 'USA') {
        $recordPath=Join-Path $build 'edition-runtime.json'
        if (!(Test-Path -LiteralPath $recordPath -PathType Leaf)) {
            throw 'USA disc recognized. This installation does not include a compatible USA runtime.'
        }
        $record=Get-Content -LiteralPath $recordPath -Raw | ConvertFrom-Json
        if ($record.Schema -ne 1 -or $record.Edition -cne 'USA' -or
            [MajinDisc.Image]::EditionForHash([string]$record.DiscSha256) -cne 'USA') {
            throw 'Invalid USA runtime manifest.'
        }
        $binaries=if ($Configuration -eq 'Debug') {
            @('majin.exe','rexruntimed.dll','rexgpu-xenosd.dll','TracyClientd.dll')
        } else {
            @('majin.exe','rexruntime.dll','rexgpu-xenos.dll')
        }
        foreach ($name in $binaries) {
            $path=Join-Path $build $name
            $expected=[string]$record.Binaries.$name
            if ($expected -notmatch '^[0-9a-f]{64}$' -or !(Test-Path -LiteralPath $path -PathType Leaf) -or
                (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $expected) {
                throw "USA runtime failed file verification: $name."
            }
        }
        $supports60=($record.Supports60Fps -is [bool] -and $record.Supports60Fps)
    }
    return [pscustomobject]@{Directory=$build; Executable=(Join-Path $build 'majin.exe'); StateRoot=$runtime; Supports60Fps=$supports60}
}

function Save-MajinGameDataPath {
    param([Parameter(Mandatory=$true)][string]$Path,
          [string]$ProjectRoot=(Split-Path $PSScriptRoot -Parent),
          [ValidateSet('Debug','Release')][string]$Configuration='Release',
          [switch]$WithEdition)
    $resolved=Resolve-MajinGameData -Path $Path -WithEdition
    $runtime=Get-MajinEditionRuntime -Edition $resolved.Edition -Configuration $Configuration -ProjectRoot $ProjectRoot
    $folder=Join-Path $ProjectRoot 'private'
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    $config=Join-Path $folder 'game-data.json'
    $temp=Join-Path $folder ('game-data.'+[Guid]::NewGuid().ToString('N')+'.tmp')
    try {
        @{GameDataRoot=$resolved.Path} | ConvertTo-Json | Set-Content -LiteralPath $temp -Encoding UTF8
        Move-Item -LiteralPath $temp -Destination $config -Force
    } finally {if(Test-Path -LiteralPath $temp){Remove-Item -LiteralPath $temp}}
    if ($WithEdition) {
        $resolved | Add-Member -NotePropertyName Supports60Fps -NotePropertyValue $runtime.Supports60Fps
        return $resolved
    }
    return $resolved.Path
}
