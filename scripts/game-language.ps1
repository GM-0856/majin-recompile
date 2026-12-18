# These tables describe the two supported disc revisions, not the Windows UI locales.
$majinGameLanguages = [ordered]@{
    'en'    = @{ Name='English';             X360=1;  Country=35; UsaCode='en' }
    'pt-PT' = @{ Name='Portuguese (Portugal)'; X360=9;  Country=84 }
    'es'    = @{ Name='Spanish';             X360=5;  Country=31; UsaCode='sp' }
    'fr'    = @{ Name='French';              X360=4;  Country=34; UsaCode='fr' }
    'de'    = @{ Name='German';              X360=3;  Country=24 }
    'it'    = @{ Name='Italian';             X360=6;  Country=50 }
    'nl'    = @{ Name='Dutch';               X360=16; Country=74 }
    'ru'    = @{ Name='Russian';             X360=12; Country=88 }
}

function Get-MajinGameLanguageCodes([string]$Edition) {
    switch ($Edition) {
        'PAL' { $majinGameLanguages.Keys }
        'USA' { $majinGameLanguages.Keys | Where-Object { $majinGameLanguages[$_].ContainsKey('UsaCode') } }
    }
}

function Test-MajinGameLanguageRuntime($Runtime, [string]$Edition, [string]$Configuration) {
    $manifest = Join-Path $Runtime.Directory 'game-language.json'
    if (!(Test-Path -LiteralPath $manifest -PathType Leaf)) { return $false }
    try {
        $info = Get-Content -LiteralPath $manifest -Encoding UTF8 -Raw | ConvertFrom-Json
        if ($info.Schema -ne 1 -or $info.Edition -cne $Edition -or $info.Sha256 -notmatch '^[a-f0-9]{64}$') {
            return $false
        }
        $component = if ($Edition -eq 'USA') { $Runtime.Executable } else {
            $name = if ($Configuration -eq 'Debug') { 'rexruntimed.dll' } else { 'rexruntime.dll' }
            Join-Path $Runtime.Directory $name
        }
        return (Test-Path -LiteralPath $component -PathType Leaf) -and
            ((Get-FileHash -LiteralPath $component -Algorithm SHA256).Hash -eq $info.Sha256)
    } catch { return $false }
}

function Resolve-MajinGameLanguage([string]$Edition, [string]$Choice, [string]$LauncherLanguage) {
    $available = @(Get-MajinGameLanguageCodes $Edition)
    $code = $Choice
    if ($Choice -eq 'FollowLauncher') {
        $code = if ($LauncherLanguage -eq 'pt-BR') { 'pt-PT' } else { $LauncherLanguage }
        if ($code -notin $available) { $code = 'en' }
    }
    if ($code -notin $available) { throw "Game language '$Choice' is unavailable for the $Edition disc." }
    $language = $majinGameLanguages[$code]
    $arguments = if ($Edition -eq 'USA') {
        "--majin_text_language=$($language.UsaCode)"
        "--majin_audio_language=$($language.UsaCode)"
    } else {
        "--user_language=$($language.X360)"
        "--user_country=$($language.Country)"
    }
    [pscustomobject]@{ Code=$code; Arguments=@($arguments) }
}
