param([Parameter(Mandatory=$true)][string]$Path,
      [ValidateSet('Debug','Release')][string]$Configuration='Release')
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'game-data.ps1')
$selected=Save-MajinGameDataPath -Path $Path -Configuration $Configuration
Write-Output "Game-data folder saved: $selected"
Write-Output 'No game files or saves were moved. The launcher and run.ps1 will use this folder.'
