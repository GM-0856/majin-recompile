param([switch]$ValidateOnly, [switch]$ValidateLaunch,
      [string]$ValidationLanguage,
      [string[]]$ValidationGameDataPaths,
      [ValidateSet('Debug','Release')][string]$Configuration='Release')
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path (Join-Path (Split-Path $PSScriptRoot -Parent) 'reports') | Out-Null
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()
$settingsPath = Join-Path (Split-Path $PSScriptRoot -Parent) 'private/launcher.json'
$languagePath = Join-Path (Split-Path $settingsPath -Parent) 'launcher-language.json'
$languages = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'launcher-languages.json') -Encoding UTF8 -Raw | ConvertFrom-Json
$languageKeys = @($languages.displayNames.PSObject.Properties.Name)
$script:language = 'en'
if (Test-Path -LiteralPath $languagePath -PathType Leaf) {
    try {
        $storedLanguage = Get-Content -LiteralPath $languagePath -Encoding UTF8 -Raw | ConvertFrom-Json
        if ($storedLanguage -in $languageKeys) { $script:language = $storedLanguage }
    } catch { Write-Warning 'Unable to read the launcher language preference.' }
}
if ($ValidateOnly -and $ValidationLanguage) {
    if ($ValidationLanguage -cnotin $languageKeys) { throw 'Unknown launcher language for validation.' }
    $script:language = $ValidationLanguage
}
$localizedLabels = [Collections.Generic.List[object]]::new()
$localizedChoices = [Collections.Generic.List[object]]::new()
$script:refreshingLanguage = $false
function Phrase([string]$text) {
    $table = $languages.PSObject.Properties[$script:language]
    if ($table) {
        $translation = $table.Value.PSObject.Properties[$text]
        if ($translation) { return [string]$translation.Value }
    }
    return $text
}
function Set-LocalizedLabel($control,[string]$text) {
    $control.Text = Phrase $text
    $localizedLabels.Add(@{Control=$control;Text=$text})
}
function Set-LocalizedChoices($control,[string[]]$items) {
    $control.Items.AddRange([object[]]@($items | ForEach-Object {Phrase $_}))
    $localizedChoices.Add(@{Control=$control;Items=$items})
}
. (Join-Path $PSScriptRoot 'frame-rate.ps1')
. (Join-Path $PSScriptRoot 'game-language.ps1')
$nativePath=Join-Path (Split-Path $PSScriptRoot -Parent) ('prototype/out/build/win-amd64-'+$Configuration.ToLower()+'/majin.exe')
$has60=Test-Majin60Binary -Path $nativePath
$form = New-Object System.Windows.Forms.Form
$form.Text = 'Majin FK Launcher'
$form.ClientSize = New-Object System.Drawing.Size(1060,670)
$form.StartPosition = 'CenterScreen'
$form.FormBorderStyle = 'FixedDialog'
$form.MaximizeBox = $false
$form.Font = New-Object System.Drawing.Font('Segoe UI',10)
$form.BackColor = [System.Drawing.Color]::FromArgb(20,29,28)
$form.ForeColor = [System.Drawing.Color]::FromArgb(235,235,218)
$assetRoot = Join-Path (Split-Path $PSScriptRoot -Parent) 'assets/launcher'
$imagePath = Join-Path $assetRoot 'background.png'
$logoPath = Join-Path $assetRoot 'logo.png'
$launcherLogo = $null
if (Test-Path -LiteralPath $logoPath) { $launcherLogo = [System.Drawing.Image]::FromFile($logoPath) }
$iconPath = Join-Path $assetRoot 'majin-fk.ico'
$launcherIcon = $null
if (Test-Path -LiteralPath $iconPath) {
    $launcherIcon = New-Object System.Drawing.Icon($iconPath)
    $form.Icon = $launcherIcon
}
$form.BackgroundImageLayout = 'Zoom'
if (Test-Path -LiteralPath $imagePath) { $form.BackgroundImage = [System.Drawing.Image]::FromFile($imagePath) }
$paintBackground={
    param($sender,$eventArgs)
    # Minimized/transitional windows may have an empty client area.
    if($sender.ClientSize.Width -le 0 -or $sender.ClientSize.Height -le 0){return}
    $rect = New-Object System.Drawing.Rectangle(0,0,[Math]::Min(520,$sender.ClientSize.Width),$sender.ClientSize.Height)
    $shade = New-Object System.Drawing.Drawing2D.LinearGradientBrush($rect,
        [System.Drawing.Color]::FromArgb(250,12,23,22),
        [System.Drawing.Color]::FromArgb(0,12,23,22),0.0)
    try {$eventArgs.Graphics.FillRectangle($shade,$rect)} finally {$shade.Dispose()}
}
$form.Add_Paint($paintBackground)
function Add-Label($text,$y,$width=385,$x=32,$parent=$form) {
    $label = New-Object System.Windows.Forms.Label
    Set-LocalizedLabel $label $text
    $label.BackColor=[System.Drawing.Color]::Transparent; $label.SetBounds($x,$y,$width,28); $parent.Controls.Add($label)
}
function Add-Choice($title,$y,$items,$x=32,$parent=$form,$labelWidth=150,$choiceWidth=230,[switch]$LiteralItems) {
    Add-Label $title $y $labelWidth $x $parent
    $box=New-Object System.Windows.Forms.ComboBox
    $box.DropDownStyle='DropDownList'; $box.SetBounds(($x+$labelWidth+5),$y,$choiceWidth,28)
    $box.BackColor=[System.Drawing.Color]::FromArgb(38,49,46); $box.ForeColor=$form.ForeColor; $box.FlatStyle='Flat'
    if ($LiteralItems) { $box.Items.AddRange([object[]]$items) }
    else { Set-LocalizedChoices $box $items }
    $box.SelectedIndex=0
    $parent.Controls.Add($box); $box.BringToFront(); return $box
}
$heading = New-Object System.Windows.Forms.Label
$heading.BackColor=[System.Drawing.Color]::Transparent
$heading.SetBounds(28,12,720,124)
$heading.Add_Paint({
    param($sender,$eventArgs)
    if (!$launcherLogo) {return}
    # Ignore the supplied logo's transparent outer padding only while drawing.
    # Keep the original PNG unchanged, and preserve the lettering's aspect ratio.
    $sourceRect=New-Object System.Drawing.Rectangle(24,168,2067,385)
    $factor=[Math]::Min($sender.ClientSize.Width/[double]$sourceRect.Width,
        $sender.ClientSize.Height/[double]$sourceRect.Height)
    if($factor -le 0){return}
    $destination=New-Object System.Drawing.Rectangle(0,0,
        [int][Math]::Round($sourceRect.Width*$factor),[int][Math]::Round($sourceRect.Height*$factor))
    $eventArgs.Graphics.InterpolationMode=[System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $eventArgs.Graphics.DrawImage($launcherLogo,$destination,$sourceRect,[System.Drawing.GraphicsUnit]::Pixel)
})
$form.Controls.Add($heading)

Add-Label 'DISPLAY SETTINGS' 145
$languagePanel=New-Object System.Windows.Forms.Panel
$languagePanel.SetBounds(444,175,456,120)
$languagePanel.BackColor=[System.Drawing.Color]::FromArgb(21,32,29)
$languagePanel.ForeColor=$form.ForeColor
$form.Controls.Add($languagePanel)
$languageChoice=Add-Choice 'Launcher language' 12 @($languages.displayNames.PSObject.Properties.Value) 12 $languagePanel 152 266 -LiteralItems
$languageChoice.SelectedIndex=[Array]::IndexOf($languageKeys,$script:language)
$gameLanguageChoice=Add-Choice 'Game language' 49 @('Follow launcher language') 12 $languagePanel 152 266
$gameLanguageInfo=New-Object System.Windows.Forms.Label
$gameLanguageInfo.SetBounds(12,86,426,24)
$gameLanguageInfo.BackColor=[System.Drawing.Color]::Transparent
$languagePanel.Controls.Add($gameLanguageInfo)
$size=Add-Choice 'Window size' 185 @('1280x720','1920x1080','2560x1440','3840x2160')
$mode=Add-Choice 'Display mode' 225 @('Fullscreen','Windowed')
$scale=Add-Choice 'Render scale' 265 @('1x - Native (720p)','2x - 1440p (experimental)','3x - 2160p (experimental)')
$effect=Add-Choice 'Anti-aliasing' 305 @('Original','FXAA')
$sync=Add-Choice 'VSync / FPS' 345 @('On','Off')
$sync.Width=112
$frameRate=New-Object System.Windows.Forms.ComboBox
$frameRate.DropDownStyle='DropDownList';$frameRate.SetBounds(307,345,128,28)
$frameRate.BackColor=$sync.BackColor;$frameRate.ForeColor=$sync.ForeColor;$frameRate.FlatStyle='Flat'
Set-LocalizedChoices $frameRate @('Original','60 FPS (test)')
$frameRate.SelectedIndex=0
$form.Controls.Add($frameRate)
$frameRate.Enabled=$has60
$upscalerKeys=@('Off','FSR31','XeSS')
$upscaler=Add-Choice 'Upscaling' 385 @('Off','FSR 3.1 (test)','XeSS-SR (test)')
$hasUpscaler=$false
foreach ($prototype in 'prototype','prototype-usa') {
    $marker=Join-Path (Split-Path $PSScriptRoot -Parent) "$prototype/out/build/win-amd64-$($Configuration.ToLowerInvariant())/scene-upscaling.json"
    if (Test-Path -LiteralPath $marker -PathType Leaf) { $hasUpscaler=$true; break }
}
$upscaler.Enabled=$hasUpscaler
$renderingKeys = @('Default','ROV','RTV')
$renderingPath=Add-Choice 'Rendering path' 425 @('Default','ROV Compatibility','RTV Compatibility (test)')
$renderTooltip=New-Object System.Windows.Forms.ToolTip
$frameRateHelp=if ($has60) { 'Experimental 60 FPS mode. VSync is independent. See FPS_60.md.' } else {
    'This build only supports the original frame rate.'
}
$upscalingHelp='Temporal upscaling uses Direct3D 12, 1x internal rendering and RTV. Select a 1080p or 1440p window size.'
if (!$hasUpscaler) { $upscalingHelp='This installation does not include the temporal upscaling test build.' }
function Update-LauncherTooltips {
    $renderTooltip.SetToolTip($frameRate,(Phrase $frameRateHelp))
    $renderTooltip.SetToolTip($renderingPath,(Phrase 'If the screen turns black, try RTV or ROV Compatibility.'))
    $renderTooltip.SetToolTip($upscaler,(Phrase $upscalingHelp))
}
Update-LauncherTooltips
$inputMode=Add-Choice 'Input' 465 @('Controller','Keyboard + mouse (test)')
$controlHelp=New-Object System.Windows.Forms.Button
Set-LocalizedLabel $controlHelp 'Controls / sensitivity'
$controlHelp.SetBounds(187,497,230,28)
$controlHelp.FlatStyle='Flat'
$controlHelp.BackColor=[System.Drawing.Color]::FromArgb(38,49,46)
$form.Controls.Add($controlHelp)
$script:mouseSensitivity=1.0
$rows=@(
    @('WASD','Move (left stick)'),
    @('Mouse / IJKL','Camera (right stick)'),
    @('Space','Jump / confirm (A)'),
    @('Hold Shift','Run / dash (B)'),
    @('E','Interact / back (B)'),
    @('Left mouse','Attack (X)'),
    @('R','Roll (Y)'),
    @('Hold Q','Crouch (LT)'),
    @('Right mouse','Command Majin (RT)'),
    @('F / C','Throw mode (LB) / ability (RB)'),
    @('Arrow keys','D-pad'),
    @('V / Middle mouse','Stick clicks (LS / RS)'),
    @('Enter / Tab','Pause menu / map'),
    @('F11','In-game settings'),
    @('Esc','Exit prompt / runtime menu')
)

function Show-MajinControls([switch]$ValidateOnly) {
    $dialog=New-Object System.Windows.Forms.Form
    $dialog.Text=Phrase 'Keyboard and mouse'
    $dialog.ClientSize=New-Object System.Drawing.Size(555,505)
    $dialog.StartPosition='CenterParent'
    $dialog.FormBorderStyle='FixedDialog'
    $dialog.MaximizeBox=$false; $dialog.MinimizeBox=$false
    $dialog.Font=$form.Font; $dialog.BackColor=$form.BackColor; $dialog.ForeColor=$form.ForeColor
    $y=15
    foreach($row in $rows){
        $key=New-Object System.Windows.Forms.Label
        $key.Text=Phrase $row[0]; $key.SetBounds(20,$y,150,23)
        $key.ForeColor=[System.Drawing.Color]::FromArgb(236,225,173)
        $action=New-Object System.Windows.Forms.Label
        $action.Text=Phrase $row[1]; $action.SetBounds(173,$y,358,23)
        $dialog.Controls.AddRange(@($key,$action))
        $y+=23
    }
    $note=New-Object System.Windows.Forms.Label
    $note.Text=Phrase 'Xbox prompts remain in-game. Actions depend on context.'
    $note.SetBounds(20,370,510,43); $dialog.Controls.Add($note)
    $caption=New-Object System.Windows.Forms.Label
    $caption.Text=Phrase 'Mouse sensitivity'; $caption.SetBounds(20,420,225,28)
    $dialog.Controls.Add($caption)
    $sensitivity=New-Object System.Windows.Forms.NumericUpDown
    $sensitivity.SetBounds(246,420,115,28); $sensitivity.DecimalPlaces=2
    $sensitivity.Minimum=0.01; $sensitivity.Maximum=10; $sensitivity.Increment=0.1
    $sensitivity.Value=[decimal]$script:mouseSensitivity
    $dialog.Controls.Add($sensitivity)
    $ok=New-Object System.Windows.Forms.Button
    $ok.Text='OK'; $ok.SetBounds(410,455,120,32); $ok.DialogResult='OK'
    $dialog.Controls.Add($ok); $dialog.AcceptButton=$ok
    try {
        if ($ValidateOnly) {
            foreach ($control in $dialog.Controls) {
                if (!$dialog.ClientRectangle.Contains($control.Bounds)) { throw 'A controls dialog field is clipped.' }
                foreach ($other in $dialog.Controls) {
                    if ($control -ne $other -and $control.Bounds.IntersectsWith($other.Bounds)) {
                        throw 'Controls dialog fields overlap.'
                    }
                }
            }
            if ($dialog.Controls.Count -ne 2*$rows.Count+4) { throw 'Controls dialog is incomplete.' }
        } elseif ($dialog.ShowDialog($form) -eq 'OK') {
            $script:mouseSensitivity=[double]$sensitivity.Value
        }
    } finally { $dialog.Dispose() }
}
$controlHelp.Add_Click({ Show-MajinControls })

$script:recordPerformance=$true
$script:includeHardware=$false
function Show-MajinDiagnosticsOptions([switch]$ValidateOnly) {
    $dialog=New-Object System.Windows.Forms.Form
    $dialog.Text=Phrase 'Local diagnostics / privacy'
    $dialog.ClientSize=New-Object System.Drawing.Size(570,355)
    $dialog.StartPosition='CenterParent';$dialog.FormBorderStyle='FixedDialog'
    $dialog.MaximizeBox=$false;$dialog.MinimizeBox=$false
    $dialog.Font=$form.Font;$dialog.BackColor=$form.BackColor;$dialog.ForeColor=$form.ForeColor
    $frames=New-Object System.Windows.Forms.CheckBox
    $frames.Text=Phrase 'Record FPS / frame times locally'
    $frames.SetBounds(20,16,530,30);$frames.Checked=$script:recordPerformance
    $dialog.Controls.Add($frames)
    $hardware=New-Object System.Windows.Forms.CheckBox
    $hardware.Text=Phrase 'Include optional CPU, RAM and GPU/driver details'
    $hardware.SetBounds(20,54,530,30);$hardware.Checked=$script:includeHardware
    $dialog.Controls.Add($hardware)
    $explanation=New-Object System.Windows.Forms.Label
    $explanation.SetBounds(20,98,530,172)
    $explanation.Text=if ($script:language -eq 'en') {
        "Files stay in reports. No automatic upload or online tracking.`nFrame CSV measures guest swap intervals, including pauses/loading.`nThe active graphics adapter already appears in the game log.`nOptional hardware details exclude account/computer names, serial numbers, UUIDs, IP/MAC addresses and installed applications.`nReview the diagnostic ZIP before sharing it."
    } else { Phrase 'Diagnostic privacy notes' }
    $dialog.Controls.Add($explanation)
    $collect=New-Object System.Windows.Forms.Button
    $collect.Text=Phrase 'Create diagnostic ZIP';$collect.SetBounds(20,280,220,40)
    $dialog.Controls.Add($collect)
    $collect.Add_Click({
        $dialog.UseWaitCursor=$true;$collect.Enabled=$false
        try {
            $result=& (Join-Path $PSScriptRoot 'collect-diagnostics.ps1') -IncludeHardware:$hardware.Checked -SkipHardware:(!$hardware.Checked)
            [void][System.Windows.Forms.MessageBox]::Show(($result -join "`n"),(Phrase 'Local diagnostic ZIP'))
        }catch{[void][System.Windows.Forms.MessageBox]::Show((Phrase 'Unable to collect diagnostics. Game logs remain in reports.'),(Phrase 'Diagnostics'))}
        finally{$dialog.UseWaitCursor=$false;$collect.Enabled=$true}
    }.GetNewClosure())
    $ok=New-Object System.Windows.Forms.Button
    $ok.Text='OK';$ok.SetBounds(430,280,120,40);$ok.DialogResult='OK'
    $dialog.Controls.Add($ok);$dialog.AcceptButton=$ok
    if($ValidateOnly){
        foreach($control in $dialog.Controls){
            if(!$dialog.ClientRectangle.Contains($control.Bounds)){throw 'Diagnostic privacy control is clipped.'}
            foreach($other in $dialog.Controls){if($other -ne $control -and $control.Bounds.IntersectsWith($other.Bounds)){throw 'Diagnostic privacy controls overlap.'}}
        }
        if($frames.Checked -ne $script:recordPerformance -or $hardware.Checked -ne $script:includeHardware){throw 'Diagnostic preferences were not restored.'}
        Write-Output 'Diagnostic privacy layout and preferences verified; no collection or upload.'
    }elseif($dialog.ShowDialog($form) -eq 'OK'){
        $script:recordPerformance=$frames.Checked;$script:includeHardware=$hardware.Checked
    }
    $dialog.Dispose()
}
$diagnostics=New-Object System.Windows.Forms.Button
Set-LocalizedLabel $diagnostics 'Diagnostics / privacy'
$diagnostics.SetBounds(430,538,204,46)
$diagnostics.FlatStyle='Flat';$diagnostics.BackColor=[System.Drawing.Color]::FromArgb(38,49,46)
$form.Controls.Add($diagnostics)
$diagnostics.Add_Click({Show-MajinDiagnosticsOptions})

$saved=$null
if (Test-Path -LiteralPath $settingsPath) {
    try {
        $saved=Get-Content -LiteralPath $settingsPath -Raw | ConvertFrom-Json
        if ($size.Items.Contains([string]$saved.WindowSize)) { $size.SelectedItem=[string]$saved.WindowSize }
        if ($saved.Fullscreen -is [bool]) { $mode.SelectedIndex=[int](-not $saved.Fullscreen) }
        if ($saved.VSync -is [bool]) { $sync.SelectedIndex=[int](-not $saved.VSync) }
        if ($saved.RenderScale -in @(1,2,3)) { $scale.SelectedIndex=[int]$saved.RenderScale-1 }
        if ($has60 -and $saved.FrameRateMode -eq '60') { $frameRate.SelectedIndex=1 }
        $pathIndex = [Array]::IndexOf($renderingKeys,[string]$saved.RenderingPath)
        if ($pathIndex -ge 0) { $renderingPath.SelectedIndex=$pathIndex }
        $upscalerIndex=[Array]::IndexOf($upscalerKeys,[string]$saved.Upscaler)
        if ($hasUpscaler -and $upscalerIndex -ge 0) { $upscaler.SelectedIndex=$upscalerIndex }
        if ($saved.PostEffect -eq 'fxaa') { $effect.SelectedIndex=1 }
        if ($saved.RecordPerformance -is [bool]) { $script:recordPerformance=$saved.RecordPerformance }
        if ($saved.IncludeHardware -is [bool]) { $script:includeHardware=$saved.IncludeHardware }
        if ($saved.InputMode -eq 'KeyboardMouse') { $inputMode.SelectedIndex=1 }
        if ($saved.MouseSensitivity -is [ValueType] -and $saved.MouseSensitivity -ge 0.01 -and $saved.MouseSensitivity -le 10) {
            $script:mouseSensitivity=[double]$saved.MouseSensitivity
        }
    } catch {
        [System.Windows.Forms.MessageBox]::Show((Phrase 'Saved settings could not be read. Defaults will be used.'),'Majin') | Out-Null
    }
}
$manualScale=$scale.SelectedIndex
$manualPath=$renderingPath.SelectedIndex
function Update-MajinUpscalingChoice {
    $active=$upscaler.SelectedIndex -gt 0
    if ($active -and $scale.Enabled) {
        $script:manualScale=$scale.SelectedIndex
        $script:manualPath=$renderingPath.SelectedIndex
    }
    if ($active) {
        if ($size.SelectedItem -notin @('1920x1080','2560x1440')) { $size.SelectedItem='1920x1080' }
        $scale.SelectedIndex=0
        $renderingPath.SelectedIndex=2
    } elseif (!$scale.Enabled) {
        $scale.SelectedIndex=$manualScale
        $renderingPath.SelectedIndex=$manualPath
    }
    $scale.Enabled=!$active
    $renderingPath.Enabled=!$active
}
$upscaler.Add_SelectedIndexChanged({if (!$script:refreshingLanguage) { Update-MajinUpscalingChoice }})
$size.Add_SelectedIndexChanged({
    if (!$script:refreshingLanguage -and $upscaler.SelectedIndex -gt 0 -and $size.SelectedItem -notin @('1920x1080','2560x1440')) {
        $size.SelectedItem='1920x1080'
    }
})
Update-MajinUpscalingChoice
. (Join-Path $PSScriptRoot 'game-data.ps1')
$gameLanguageByEdition=@{ PAL='FollowLauncher'; USA='FollowLauncher' }
foreach ($edition in 'PAL','USA') {
    $preference=[string]$saved.GameLanguages.$edition
    if ($preference -cin @(Get-MajinGameLanguageCodes $edition)) { $gameLanguageByEdition[$edition]=$preference }
}
$script:gameLanguageEdition=''
$script:gameLanguageSupported=$false
$script:changingGameLanguageOptions=$false
function Update-GameLanguageInfo {
    $gameLanguageInfo.Text=if ($script:gameLanguageSupported) {
        $effective=Resolve-MajinGameLanguage $script:gameLanguageEdition $gameLanguageByEdition[$script:gameLanguageEdition] $script:language
        (Phrase '{0} disc | Game starts in {1}') -f $script:gameLanguageEdition,(Phrase $majinGameLanguages[$effective.Code].Name)
    } elseif ($script:gameLanguageEdition) {
        Phrase 'This build does not support game language selection.'
    } else {
        Phrase 'Select or import a supported disc.'
    }
}
function Update-GameLanguageChoices {
    $script:changingGameLanguageOptions=$true
    $gameLanguageChoice.BeginUpdate()
    try {
        $gameLanguageChoice.Items.Clear()
        [void]$gameLanguageChoice.Items.Add((Phrase 'Follow launcher language'))
        if ($script:gameLanguageSupported) {
            foreach ($code in Get-MajinGameLanguageCodes $script:gameLanguageEdition) {
                [void]$gameLanguageChoice.Items.Add((Phrase $majinGameLanguages[$code].Name))
            }
            $codes=@('FollowLauncher')+@(Get-MajinGameLanguageCodes $script:gameLanguageEdition)
            $gameLanguageChoice.SelectedIndex=[Array]::IndexOf($codes,$gameLanguageByEdition[$script:gameLanguageEdition])
        } else {
            $gameLanguageChoice.SelectedIndex=0
        }
        $gameLanguageChoice.Enabled=$script:gameLanguageSupported
        $renderTooltip.SetToolTip($gameLanguageChoice,(Phrase 'Sets menus, subtitles and voices the next time you start the game.'))
        Update-GameLanguageInfo
    } finally {
        $gameLanguageChoice.EndUpdate()
        $script:changingGameLanguageOptions=$false
    }
}
function Update-GameLanguageDisc([string]$Path) {
    $script:gameLanguageEdition=''
    $script:gameLanguageSupported=$false
    try {
        $disc=Resolve-MajinGameData -Path $Path -WithEdition
        $script:gameLanguageEdition=$disc.Edition
        $runtime=Get-MajinEditionRuntime -Edition $disc.Edition -Configuration $Configuration
        $script:gameLanguageSupported=Test-MajinGameLanguageRuntime $runtime $disc.Edition $Configuration
    } catch {
        # A path may be incomplete while being edited. Play still reports exact validation errors.
    }
    Update-GameLanguageChoices
}
$gameLanguageChoice.Add_SelectedIndexChanged({
    if ($script:changingGameLanguageOptions -or !$script:gameLanguageSupported -or $gameLanguageChoice.SelectedIndex -lt 0) { return }
    $codes=@('FollowLauncher')+@(Get-MajinGameLanguageCodes $script:gameLanguageEdition)
    $gameLanguageByEdition[$script:gameLanguageEdition]=$codes[$gameLanguageChoice.SelectedIndex]
    Update-GameLanguageInfo
})
$dataLabel=New-Object System.Windows.Forms.Label
Set-LocalizedLabel $dataLabel 'Game data folder'; $dataLabel.SetBounds(32,610,150,26)
$dataLabel.BackColor=[System.Drawing.Color]::Transparent
$form.Controls.Add($dataLabel)
$dataPath=New-Object System.Windows.Forms.TextBox
$dataPath.SetBounds(187,607,500,28)
try {$dataPath.Text=Get-MajinGameDataPath} catch {$dataPath.Text=''}
$form.Controls.Add($dataPath)
$dataPath.Add_TextChanged({Update-GameLanguageDisc $dataPath.Text})
Update-GameLanguageDisc $dataPath.Text
$browse=New-Object System.Windows.Forms.Button
Set-LocalizedLabel $browse 'Browse...'; $browse.SetBounds(703,605,140,32)
$form.Controls.Add($browse)
$browse.Add_Click({
    $dialog=New-Object System.Windows.Forms.FolderBrowserDialog
    $dialog.Description=Phrase 'Select the extracted Majin game folder containing default.xex.'
    $dialog.ShowNewFolderButton=$false
    if(Test-Path -LiteralPath $dataPath.Text -PathType Container){$dialog.SelectedPath=$dataPath.Text}
    try {if($dialog.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK){$dataPath.Text=$dialog.SelectedPath}}
    finally {$dialog.Dispose()}
})
$import=New-Object System.Windows.Forms.Button
Set-LocalizedLabel $import 'Import ISO...'; $import.SetBounds(853,605,150,32)
$form.Controls.Add($import)
$import.Add_Click({
    $picker=New-Object System.Windows.Forms.OpenFileDialog
    $picker.Title=Phrase 'Select your Xbox 360 disc image'
    $picker.Filter='Xbox 360 disc image (*.iso)|*.iso'
    $disc=$null; $progressWindow=$null
    try {
        if($picker.ShowDialog($form) -ne 'OK'){return}
        . (Join-Path $PSScriptRoot 'disc-import.ps1')
        $form.UseWaitCursor=$true
        $disc=New-Object MajinDisc.Image($picker.FileName)
        $info=$disc.Details
        $details=@(
            (Phrase 'Title ID: {0}') -f $info.TitleId
            (Phrase 'Media ID: {0}') -f $info.MediaId
            (Phrase 'Version: {0}') -f $info.Version
            (Phrase 'Allowed regions: {0}') -f $info.Regions
            (Phrase 'Region mask: {0}') -f $info.RegionMask
            ''
            Phrase 'Region permissions do not identify a retail edition.'
        ) -join "`n"
        if(!$info.Supported){
            $explanation=Phrase 'This game or revision is unsupported. Nothing was imported.'
            [void][System.Windows.Forms.MessageBox]::Show("$details`n`n$explanation",(Phrase 'Unsupported disc'))
            return
        }
        $null=Get-MajinEditionRuntime -Edition $info.Edition -Configuration $Configuration
        $edition=(Phrase 'Edition: {0}') -f $info.Edition
        $gb=[Math]::Round($info.Bytes/1GB,2)
        $confirmation=(Phrase 'Import {0} GB into this installation? Existing saves are kept.') -f $gb
        if([System.Windows.Forms.MessageBox]::Show("$edition`n$details`n`n$confirmation",(Phrase 'Import ISO'),'OKCancel') -ne 'OK'){return}
        $progressWindow=New-Object System.Windows.Forms.Form
        $progressWindow.Text=Phrase 'Importing ISO'; $progressWindow.ClientSize=New-Object System.Drawing.Size(440,85)
        $progressWindow.StartPosition='CenterParent'; $progressWindow.ControlBox=$false
        $progressWindow.FormBorderStyle='FixedDialog'
        $bar=New-Object System.Windows.Forms.ProgressBar
        $bar.SetBounds(20,25,400,30); $progressWindow.Controls.Add($bar)
        $progressWindow.Show($form); $form.Enabled=$false
        $progress=[Action[int]]{param($percent) $bar.Value=$percent; [System.Windows.Forms.Application]::DoEvents()}
        $dataPath.Text=Import-MajinDisc -Image $disc -Progress $progress -Configuration $Configuration
        [void][System.Windows.Forms.MessageBox]::Show((Phrase 'Import complete. You can now press Play.'),'Majin')
    } catch {
        [void][System.Windows.Forms.MessageBox]::Show($_.Exception.Message,(Phrase 'Unable to import disc'))
    } finally {
        if($disc){$disc.Dispose()}
        if($progressWindow){$progressWindow.Close();$progressWindow.Dispose()}
        $form.Enabled=$true; $form.UseWaitCursor=$false; $picker.Dispose()
    }
})
$play=New-Object System.Windows.Forms.Button
Set-LocalizedLabel $play 'Play'; $play.SetBounds(207,538,210,46); $form.Controls.Add($play)
$cancel=New-Object System.Windows.Forms.Button
Set-LocalizedLabel $cancel 'Cancel'; $cancel.SetBounds(32,538,155,46); $form.Controls.Add($cancel)
$play.FlatStyle='Flat'
$play.BackColor=[System.Drawing.Color]::FromArgb(191,165,104)
$play.ForeColor=[System.Drawing.Color]::FromArgb(20,29,28)
$cancel.FlatStyle='Flat'
$cancel.BackColor=[System.Drawing.Color]::FromArgb(38,49,46)
$cancel.Add_Click({$form.Close()})
$form.CancelButton=$cancel
$play.Add_Click({
    try {
        $discSelection=Save-MajinGameDataPath -Path $dataPath.Text -Configuration $Configuration -WithEdition
        if (!$discSelection.Supports60Fps) { $frameRate.SelectedIndex=0 }
        $active=$upscaler.SelectedIndex -gt 0
        $scaleIndex=if ($active) { $manualScale } else { $scale.SelectedIndex }
        $pathIndex=if ($active) { $manualPath } else { $renderingPath.SelectedIndex }
        $options=@{Configuration=$Configuration; GameDataRoot=$discSelection.Path; WindowSize=[string]$size.SelectedItem; Fullscreen=($mode.SelectedIndex -eq 0);
            VSync=($sync.SelectedIndex -eq 0); RenderScale=($scaleIndex+1);
            PostEffect=(@('none','fxaa')[$effect.SelectedIndex]);
            FrameRateMode=(@('Original','60')[$frameRate.SelectedIndex]);
            RenderingPath=$renderingKeys[$pathIndex]; Upscaler=$upscalerKeys[$upscaler.SelectedIndex];
            InputMode=(@('Controller','KeyboardMouse')[$inputMode.SelectedIndex]);
            MouseSensitivity=$script:mouseSensitivity;RecordPerformance=$script:recordPerformance;IncludeHardware=$script:includeHardware}
        $folder=Split-Path $settingsPath -Parent
        New-Item -ItemType Directory -Force -Path $folder | Out-Null
        $tempPath="$settingsPath.tmp"
        $settings=$options.Clone()
        $settings.GameLanguages=$gameLanguageByEdition
        $settings | ConvertTo-Json | Set-Content -LiteralPath $tempPath -Encoding UTF8
        Move-Item -LiteralPath $tempPath -Destination $settingsPath -Force
        $options.GameLanguage=if ($script:gameLanguageSupported) { $gameLanguageByEdition[$discSelection.Edition] } else { 'FollowLauncher' }
        $options.LauncherLanguage=$script:language
        $form.Hide()
        & (Join-Path $PSScriptRoot 'run.ps1') @options -ShowOverlay
        $form.Close()
    } catch {
        if ($ValidateLaunch) { throw }
        $form.Show()
        [System.Windows.Forms.MessageBox]::Show($_.Exception.Message,(Phrase 'Unable to launch Majin')) | Out-Null
    }
})
function Update-LauncherLanguage([string]$locale) {
    $script:language=$locale
    $script:refreshingLanguage=$true
    try {
        foreach($entry in $localizedLabels) { $entry.Control.Text=Phrase $entry.Text }
        foreach($entry in $localizedChoices) {
            $choice=$entry.Control
            if($choice -eq $gameLanguageChoice) { continue }
            $index=$choice.SelectedIndex
            $choice.BeginUpdate()
            try {
                for($i=0; $i -lt $entry.Items.Count; $i++) {
                    $choice.Items[$i]=Phrase $entry.Items[$i]
                }
                $choice.SelectedIndex=$index
            } finally { $choice.EndUpdate() }
        }
        Update-LauncherTooltips
        Update-GameLanguageChoices
    } finally { $script:refreshingLanguage=$false }
}
$languageChoice.Add_SelectedIndexChanged({
    if ($languageChoice.SelectedIndex -lt 0) { return }
    Update-LauncherLanguage $languageKeys[$languageChoice.SelectedIndex]
    if (!$ValidateOnly) {
        try {
            New-Item -ItemType Directory -Force -Path (Split-Path $languagePath -Parent) | Out-Null
            $script:language | ConvertTo-Json | Set-Content -LiteralPath "$languagePath.tmp" -Encoding UTF8
            Move-Item -LiteralPath "$languagePath.tmp" -Destination $languagePath -Force
        } catch { Write-Warning 'Unable to save the launcher language preference.' }
    }
})
if ($ValidateOnly) {
    Show-MajinControls -ValidateOnly
    Show-MajinDiagnosticsOptions -ValidateOnly
    if (!$form.BackgroundImage -or !$launcherIcon -or !$launcherLogo) {throw 'Packaged launcher background, logo or icon was not loaded.'}
    Write-Output 'Launcher background, transparent logo and custom icon loaded from relative asset paths.'
    $expectedPath=switch ($saved.RenderingPath) { 'ROV' {1} 'RTV' {2} default {0} }
    $expectedUpscaler=if ($hasUpscaler -and $saved.Upscaler -in $upscalerKeys) { $saved.Upscaler } else { 'Off' }
    if ($upscalerKeys[$upscaler.SelectedIndex] -ne $expectedUpscaler) {throw 'Saved upscaler was not restored.'}
    if ($expectedUpscaler -ne 'Off') { $upscaler.SelectedIndex=0 }
    if($renderingPath.SelectedIndex -ne $expectedPath){throw 'Saved rendering path was not restored.'}
    $expectedFrame=if($has60 -and $saved -and $saved.FrameRateMode -eq '60'){1}else{0}
    if($frameRate.SelectedIndex -ne $expectedFrame){throw 'Saved frame mode was not restored.'}
    Write-Output ('Restored rendering choice: '+$renderingPath.SelectedItem)
    # Exercise the same callback with the zero-height size reported on the laptop.
    $testBitmap=New-Object System.Drawing.Bitmap(32,32)
    $testGraphics=[System.Drawing.Graphics]::FromImage($testBitmap)
    try {
        foreach($dimensions in @(@(520,0),@(0,670),@(0,0),@(32,32))){
            $testSender=[pscustomobject]@{ClientSize=(New-Object System.Drawing.Size($dimensions[0],$dimensions[1]))}
            & $paintBackground $testSender ([pscustomobject]@{Graphics=$testGraphics})
        }
        Write-Output 'Paint regression passed: zero-height, zero-width, empty and normal client areas.'
    } finally {$testGraphics.Dispose();$testBitmap.Dispose()}
    $form.ShowInTaskbar=$false
    $form.StartPosition='Manual'
    $form.Location=New-Object System.Drawing.Point(-10000,-10000)
    $form.Show()
    $form.CreateControl()
    $form.PerformLayout()
    foreach ($choice in @($languageChoice,$gameLanguageChoice,$size,$mode,$scale,$effect,$sync,$frameRate,$upscaler,$renderingPath,$inputMode,$dataPath,$browse,$import)) {
        if (!$choice.Parent.ClientRectangle.Contains($choice.Bounds)) { throw 'A selection field is clipped.' }
        foreach ($control in $choice.Parent.Controls) {
            if ($control -ne $choice -and $control.Bounds.IntersectsWith($choice.Bounds)) {
                throw 'A selection field overlaps another control.'
            }
        }
    }
    $size.SelectedItem='2560x1440'
    $mode.SelectedIndex=1
    $scale.SelectedIndex=1
    $effect.SelectedIndex=1
    $sync.SelectedIndex=1
    $frameRate.SelectedIndex=1
    $inputMode.SelectedIndex=1
    $renderingPath.SelectedIndex=1
    if($renderingPath.SelectedItem -ne (Phrase 'ROV Compatibility')){throw 'ROV selection failed.'}
    $renderingPath.SelectedIndex=2
    if($renderingPath.SelectedItem -ne (Phrase 'RTV Compatibility (test)')){throw 'RTV selection failed.'}
    if($inputMode.SelectedItem -ne (Phrase 'Keyboard + mouse (test)')){throw 'Input selection failed.'}
    if ($size.SelectedItem -ne '2560x1440' -or $scale.SelectedIndex -ne 1) { throw 'Selection validation failed.' }
    $selectedLocale=$languageChoice.SelectedIndex
    $layoutIssues=[Collections.Generic.List[string]]::new()
    for($index=0; $index -lt $languageKeys.Count; $index++) {
        $languageChoice.SelectedIndex=$index
        if ($script:language -ne $languageKeys[$index] -or $play.Text -ne (Phrase 'Play') -or
            $renderingPath.SelectedIndex -ne 2 -or $size.SelectedItem -ne '2560x1440') {
            throw 'Changing launcher language changed active choices or left a label untranslated.'
        }
        foreach ($entry in $localizedLabels) {
            $caption=$entry.Control
            if ([System.Windows.Forms.TextRenderer]::MeasureText($caption.Text,$caption.Font).Width -gt $caption.Width) {
                $layoutIssues.Add("The '$($entry.Text)' label does not fit in $script:language.")
            }
        }
        foreach ($choice in @($languageChoice,$gameLanguageChoice,$size,$mode,$scale,$effect,$sync,$frameRate,$upscaler,$renderingPath,$inputMode)) {
            foreach ($item in $choice.Items) {
                if ([System.Windows.Forms.TextRenderer]::MeasureText($item,$choice.Font).Width -gt ($choice.Width-20)) {
                    $layoutIssues.Add("The '$item' option does not fit in $script:language.")
                }
            }
        }
    }
    if ($layoutIssues.Count) { throw ($layoutIssues -join "`n") }
    $languageChoice.SelectedIndex=$selectedLocale
    Write-Output ('Verified localized launcher controls: '+$script:language)
    if ($ValidationGameDataPaths) {
        $originalPath=$dataPath.Text
        $originalChoices=$gameLanguageByEdition.Clone()
        $testChoices=@{ PAL='pt-PT'; USA='fr' }
        foreach ($path in $ValidationGameDataPaths) {
            $dataPath.Text=$path
            $testEdition=$script:gameLanguageEdition
            if (!$gameLanguageChoice.Enabled -or !$testEdition) { throw 'Game language selector is disabled for a test disc.' }
            $codes=@('FollowLauncher')+@(Get-MajinGameLanguageCodes $testEdition)
            $expectedItems=$codes | ForEach-Object {
                if ($_ -eq 'FollowLauncher') { Phrase 'Follow launcher language' } else { Phrase $majinGameLanguages[$_].Name }
            }
            if (($gameLanguageChoice.Items -join '|') -cne ($expectedItems -join '|')) { throw 'Incorrect edition language list.' }
            $gameLanguageChoice.SelectedIndex=[Array]::IndexOf($codes,$testChoices[$testEdition])
            if ($gameLanguageByEdition[$testEdition] -cne $testChoices[$testEdition]) { throw 'Manual game language was not selected.' }
        }
        foreach ($path in $ValidationGameDataPaths) {
            $dataPath.Text=$path
            $testEdition=$script:gameLanguageEdition
            if ($gameLanguageChoice.SelectedItem -cne (Phrase $majinGameLanguages[$testChoices[$testEdition]].Name)) {
                throw 'Switching discs changed the game language preference.'
            }
        }
        $dataPath.Text=''
        if ($gameLanguageChoice.Enabled) { throw 'Game languages are available without a disc.' }
        foreach ($edition in 'PAL','USA') { $gameLanguageByEdition[$edition]=$originalChoices[$edition] }
        $dataPath.Text=$originalPath
        Write-Output 'Verified edition-specific game language menus and manual choice retention across disc switches.'
    }
    if ($hasUpscaler) {
        $renderingPath.SelectedIndex=1
        foreach ($index in 1,2) {
            $upscaler.SelectedIndex=$index
            if ($scale.SelectedIndex -ne 0 -or $scale.Enabled -or $renderingPath.SelectedIndex -ne 2 -or $renderingPath.Enabled) {
                throw 'Temporal upscaling must select 720p internal rendering and RTV.'
            }
        }
        $size.SelectedItem='3840x2160'
        if ($size.SelectedItem -ne '1920x1080') { throw 'Upscaler accepted an unsupported output size.' }
        $upscaler.SelectedIndex=0
        if (!$scale.Enabled -or $scale.SelectedIndex -ne 1 -or !$renderingPath.Enabled -or $renderingPath.SelectedIndex -ne 1) {
            throw 'Turning off upscaling must restore manual rendering settings.'
        }
        Write-Output 'FSR 3.1 and XeSS-SR selection, resolution limits and manual settings restoration verified.'
    }
    $bitmap=New-Object System.Drawing.Bitmap($form.Width,$form.Height)
    $form.DrawToBitmap($bitmap,(New-Object System.Drawing.Rectangle(0,0,$form.Width,$form.Height)))
    $bitmap.Save((Join-Path (Split-Path $PSScriptRoot -Parent) 'reports/launcher-preview.png'))
    $bitmap.Dispose()
    Write-Output 'Settings and import controls are unobstructed; editable selections verified. Preview rendered.'
} elseif ($ValidateLaunch) {
    $form.ShowInTaskbar=$false
    $form.StartPosition='Manual'
    $form.Location=New-Object System.Drawing.Point(-10000,-10000)
    $form.Show()
    $play.PerformClick()
} else {
    [void]$form.ShowDialog()
}
if ($form.BackgroundImage) { $form.BackgroundImage.Dispose() }
$renderTooltip.Dispose()
$form.Dispose()
if ($launcherIcon) { $launcherIcon.Dispose() }
if ($launcherLogo) { $launcherLogo.Dispose() }
