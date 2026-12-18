param([ValidateSet('Debug','Release')][string]$Configuration = 'Debug',
      [ValidateSet('1280x720','1920x1080','2560x1440','3840x2160')][string]$WindowSize = '1280x720',
      [bool]$Fullscreen = $true, [bool]$VSync = $true,
      [ValidateRange(1,3)][int]$RenderScale = 1,
      [ValidateSet('none','fxaa')][string]$PostEffect = 'none',
      [ValidateSet('Default','ROV','RTV')][string]$RenderingPath = 'Default',
      [ValidateSet('Off','FSR31','XeSS')][string]$Upscaler = 'Off',
      [ValidateSet('Controller','KeyboardMouse')][string]$InputMode = 'Controller',
      [ValidateRange(0.01,10)][double]$MouseSensitivity = 1.0,
      [bool]$RecordPerformance = $true, [bool]$IncludeHardware = $false,
      [ValidateSet('Original','60')][string]$FrameRateMode='Original',
      [string]$GameDataRoot,
      [string]$GameLanguage='FollowLauncher',
      [string]$LauncherLanguage='en',
      [switch]$ShowOverlay,
      [switch]$Preview)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path (Join-Path (Split-Path $PSScriptRoot -Parent) 'reports') | Out-Null
$projectRoot = Split-Path $PSScriptRoot -Parent
. (Join-Path $PSScriptRoot 'game-data.ps1')
. (Join-Path $PSScriptRoot 'game-language.ps1')
if([string]::IsNullOrWhiteSpace($GameDataRoot)){$GameDataRoot=Get-MajinGameDataPath}
$selected=Resolve-MajinGameData -Path $GameDataRoot -WithEdition
$game=$selected.Path
$runtime=Get-MajinEditionRuntime -Edition $selected.Edition -Configuration $Configuration -ProjectRoot $projectRoot
$build=$runtime.Directory
$exe=$runtime.Executable
if (-not (Test-Path $exe)) { throw 'Build majin.exe before running.' }
$effectiveLanguage=$null
$languageArgs=@()
if (Test-MajinGameLanguageRuntime $runtime $selected.Edition $Configuration) {
    $effectiveLanguage=Resolve-MajinGameLanguage $selected.Edition $GameLanguage $LauncherLanguage
    $languageArgs=$effectiveLanguage.Arguments
} elseif ($GameLanguage -ne 'FollowLauncher') {
    throw 'This build does not support game language selection.'
}
$dimensions = $WindowSize.Split('x')
$temporalSize=$WindowSize -in @('1920x1080','2560x1440')
$manifestPath=Join-Path $build 'scene-upscaling.json'
if ($Upscaler -ne 'Off') {
    if (!$temporalSize) { throw 'Select 1920x1080 or 2560x1440 for temporal upscaling.' }
    # The pre-HUD color and camera-motion passes require host targets at 720p.
    $RenderingPath='RTV'
    $RenderScale=1
    if (!(Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw 'This edition and configuration do not include a temporal upscaling build.'
    }
}
$checkSwitch=$ShowOverlay -and $temporalSize -and $RenderingPath -eq 'RTV' -and $RenderScale -eq 1
$validProviders=@{}
$allowLiveSwitch=$false
if (($Upscaler -ne 'Off' -or $checkSwitch) -and (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
    $manifest=$null
    try { $manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json }
    catch { if ($Upscaler -ne 'Off') { throw } }
    $plugin=Join-Path $build 'rexgpu-xenos.dll'
    $validManifest=$manifest.Schema -eq 1 -and $manifest.Edition -ceq $selected.Edition -and
        (Test-Path -LiteralPath $plugin -PathType Leaf) -and
        (Get-FileHash -LiteralPath $plugin -Algorithm SHA256).Hash -eq $manifest.PluginSha256
    if (!$validManifest -and $Upscaler -ne 'Off') {
        throw 'The temporal upscaling build does not match the selected edition.'
    }
    $checkSwitch=$checkSwitch -and $validManifest -and ($manifest.LiveSwitch -is [bool]) -and $manifest.LiveSwitch
    if ($validManifest) {
        $providers=@{
            XeSS=@('libxess.dll','251659DD84A3E84DE67C886A4186E01F3ECA49B00641906FE38BB6B807E5D5B7')
            FSR31=@('amd_fidelityfx_dx12.dll','12A5081257EC95B0B53AD51B4A87FB3C03F97FE0BBB59F9496968F8D50EF93A6')
        }
        foreach($mode in 'XeSS','FSR31'){
            if (!$checkSwitch -and $mode -ne $Upscaler) { continue }
            $providerName,$providerHash=$providers[$mode]
            $provider=Join-Path $build $providerName
            $validProviders[$mode]=(Test-Path -LiteralPath $provider -PathType Leaf) -and
                (Get-FileHash -LiteralPath $provider -Algorithm SHA256).Hash -eq $providerHash
            if ($Upscaler -eq $mode -and !$validProviders[$mode]) {
                throw "The verified upscaler component is missing or changed: $providerName."
            }
        }
    }
    $allowLiveSwitch=$checkSwitch -and $validProviders.XeSS -and $validProviders.FSR31
}
. (Join-Path $PSScriptRoot 'frame-rate.ps1')
$has60=Test-Majin60Binary -Path $exe
if(!$runtime.Supports60Fps -and $FrameRateMode -eq '60'){throw 'This USA runtime currently uses Original frame rate.'}
if($FrameRateMode -eq '60' -and !$has60){throw '60 FPS requires the matching updated game binary. Use the separate 60 FPS candidate; see FPS_60.md.'}
$sessionRoot=$runtime.StateRoot
New-Item -ItemType Directory -Force -Path $sessionRoot | Out-Null
# Persistent caches are isolated by backend, rendering path, build configuration and scale.
# PAL keeps its existing state. USA has its own state root.
$cacheKey='d3d12-'+$RenderingPath.ToLower()+'/'+$Configuration.ToLower()+'/scale-'+$RenderScale
$cacheRoot=Join-Path $sessionRoot ('cache/'+$cacheKey)
$metadataRoot=Join-Path $sessionRoot ('metadata/'+$cacheKey)
$renderTarget=switch ($RenderingPath) {
    'ROV' { 'rov' }
    'RTV' { 'rtv' }
    default { '' }
}
$allowInvalid=($RenderingPath -eq 'ROV').ToString().ToLowerInvariant()
$logPath = Join-Path $projectRoot ('reports/runtime-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '.log')
Write-Output "Runtime log: $logPath"
$launchArgs = @('--gpu_plugin','xenos','--game_data_root',$game,
    '--user_data_root',"$sessionRoot/user",'--cache_root',$cacheRoot,
    '--metadata_root',$metadataRoot,'--log_file',$logPath,
    "--window_width=$($dimensions[0])", "--window_height=$($dimensions[1])",
    "--fullscreen=$($Fullscreen.ToString().ToLowerInvariant())",
    "--vsync=$($VSync.ToString().ToLowerInvariant())",
    "--resolution_scale=$RenderScale", "--swap_post_effect=$PostEffect",
    "--render_target_path_d3d12=$renderTarget", "--gpu_allow_invalid_fetch_constants=$allowInvalid")
# RTV Compatibility enables the SDK's CPU estimate for the area of unclipped draws.
if ($RenderingPath -eq 'RTV') {
    $launchArgs += '--execute_unclipped_draw_vs_on_cpu=true',
                   '--execute_unclipped_draw_vs_on_cpu_with_scissor=true'
}
$upscaleControl=''
if ($allowLiveSwitch) {
    $upscaleControl=Join-Path $sessionRoot ('upscale-'+[Guid]::NewGuid().ToString('N')+'.request')
    $launchArgs += "--majin_upscale_control_file=$upscaleControl"
    if ($Upscaler -eq 'Off') { $launchArgs += '--majin_upscale_start_off=true' }
}
if ($Upscaler -ne 'Off' -or $allowLiveSwitch) {
    $launchArgs += "--majin_fsr_live_height=$($dimensions[1])",
                   "--majin_live_xess=$(($Upscaler -eq 'XeSS').ToString().ToLowerInvariant())",
                   '--majin_fsr_live_jitter=true','--majin_scene_probe_gpu_motion=true',
                   '--majin_scene_probe_f10=true'
}
# Explicitly disable MnK in controller mode, even if a runtime config enables it.
$mnk = ($InputMode -eq 'KeyboardMouse').ToString().ToLowerInvariant()
$launchArgs += @("--mnk_mode=$mnk", "--mnk_mouse=$mnk")
if ($InputMode -eq 'KeyboardMouse') {
    $launchArgs += "--mnk_sensitivity=$($MouseSensitivity.ToString([Globalization.CultureInfo]::InvariantCulture))"
    $bindings = [ordered]@{
        a='Space'; b='E,Shift+Shift'; x='LMB'; y='R'
        left_trigger='Q'; right_trigger='RMB'; left_shoulder='F'; right_shoulder='C'
        lstick_up='W'; lstick_down='S'; lstick_left='A'; lstick_right='D'; lstick_press='V'
        rstick_up='I'; rstick_down='K'; rstick_left='J'; rstick_right='L'; rstick_press='MMB'
        dpad_up='Up'; dpad_down='Down'; dpad_left='Left'; dpad_right='Right'
        start='Return'; back='Tab'; guide='None'
    }
    # The SDK matches modifiers exactly. Shift+Shift binds the modifier itself;
    # shifted alternatives keep movement and other actions available while running.
    foreach ($binding in $bindings.GetEnumerator()) {
        $variants = foreach ($key in $binding.Value.Split(',')) {
            $key
            if ($key -ne 'None' -and -not $key.Contains('+')) { "Shift+$key" }
        }
        $launchArgs += "--keybind_$($binding.Key)=$($variants -join ',')"
    }
}
$launchArgs += "--majin_window_fps=$((-not $Fullscreen).ToString().ToLowerInvariant())"
$launchArgs += "--majin_record_performance=$($RecordPerformance.ToString().ToLowerInvariant())"
if($RecordPerformance){$launchArgs += "--perf_log_csv=$logPath.performance.csv"}
if($has60){$launchArgs += "--majin_60fps=$(($FrameRateMode -eq '60').ToString().ToLowerInvariant())"}
$launchArgs += $languageArgs
if ($Preview) { $launchArgs; return }
. (Join-Path $PSScriptRoot 'diagnostics-common.ps1')
if($IncludeHardware){
    try {Get-MajinHardwareSummary | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath ($logPath+'.hardware.json') -Encoding UTF8}
    catch {Write-Warning 'Optional hardware details unavailable; the game will continue.'}
}
New-Item -ItemType Directory -Force -Path $cacheRoot,$metadataRoot | Out-Null
$sessionDetails=@{Configuration=$Configuration;DiscEdition=$selected.Edition;RenderingPath=$RenderingPath;RenderScale=$RenderScale;Upscaler=$Upscaler;
    RequestedGameLanguage=$GameLanguage;EffectiveGameLanguage=$effectiveLanguage.Code;
    GameDataRoot=$game;CacheRoot=$cacheRoot;MetadataRoot=$metadataRoot;
    CacheFilesBefore=@(Get-ChildItem -LiteralPath $cacheRoot -File -Recurse).Count;
    FrameRateMode=$FrameRateMode;WindowSize=$WindowSize;Fullscreen=$Fullscreen;VSync=$VSync;PostEffect=$PostEffect;
    InputMode=$InputMode;MouseSensitivity=$MouseSensitivity;RecordPerformance=$RecordPerformance;IncludeHardware=$IncludeHardware}
$sessionDetails | ConvertTo-Json | Set-Content -LiteralPath ($logPath+'.settings.json') -Encoding UTF8
$overlayReady=$false
if ($ShowOverlay) {
    try {
        if (-not ('MajinOverlay.SessionMenu' -as [type])) {
            Add-Type -Path (Join-Path $PSScriptRoot 'in-game-menu.cs') -ReferencedAssemblies @(
                'System.dll','System.Drawing.dll','System.Windows.Forms.dll','System.Web.Extensions.dll')
        }
        $overlayReady=$true
    } catch {Write-Warning "In-game settings could not be loaded. $($_.Exception.Message)"}
}
Push-Location $build
try {
    # Windows PowerShell may return immediately for a GUI executable invoked with &.
    # Wait for the actual process and read its exit code instead of $LASTEXITCODE.
    $quotedArgs = @($launchArgs | ForEach-Object {
        '"' + (($_ -replace '(\\*)"', '$1$1\"') -replace '(\\+)$', '$1$1') + '"'
    })
    $process = Start-Process -FilePath $exe -ArgumentList $quotedArgs -WorkingDirectory $build -PassThru -Wait:(-not $overlayReady)
    if ($overlayReady) {
        try {
            [MajinOverlay.SessionMenu]::WaitForGame($process, (Join-Path $projectRoot 'private/launcher.json'),
                ($sessionDetails | ConvertTo-Json -Compress), ($has60 -and $runtime.Supports60Fps),
                $upscaleControl, (Join-Path $PSScriptRoot 'launcher-languages.json'))
        } catch {Write-Warning "In-game settings became unavailable. $($_.Exception.Message)"}
        $process.WaitForExit()
    }
    if ($null -ne $process.ExitCode -and $process.ExitCode -ne 0) {
        throw "Majin exited with code $($process.ExitCode). See $logPath"
    }
} finally {
    Pop-Location
    if ($upscaleControl) {
        Remove-Item -LiteralPath $upscaleControl,"$upscaleControl.status","$upscaleControl.status.tmp" -ErrorAction SilentlyContinue
    }
    try {
        $summary=Write-MajinPerformanceSummary -LogPath $logPath
        if($RecordPerformance -and (!$summary.Frames -or !$summary.Frames.ValidIntervals)){
            Write-Warning 'No frame samples recorded. Inspect the performance summary; an older binary may be in use.'
        }
    } catch {Write-Warning 'Diagnostic summary unavailable; game logs remain in reports.'}
}
