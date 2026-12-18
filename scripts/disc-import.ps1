# ISO import helpers; independent of WinForms and external extractors.
. (Join-Path $PSScriptRoot 'game-data.ps1')
function Import-MajinDisc {
    param([Parameter(Mandatory=$true)]$Image,
          [string]$ProjectRoot=(Split-Path $PSScriptRoot -Parent),
          [Action[int]]$Progress,
          [ValidateSet('Debug','Release')][string]$Configuration='Release')
    if(!$Image.Details.Supported){throw 'Unsupported game or executable revision. No files were imported.'}
    $null=Get-MajinEditionRuntime -Edition $Image.Details.Edition -Configuration $Configuration -ProjectRoot $ProjectRoot
    $container=Join-Path $ProjectRoot 'private/imports'
    New-Item -ItemType Directory -Path $container -Force | Out-Null
    $drive=New-Object System.IO.DriveInfo([System.IO.Path]::GetPathRoot((Resolve-Path -LiteralPath $container).ProviderPath))
    if($drive.AvailableFreeSpace -lt ($Image.Details.Bytes+256MB)){throw 'Not enough free space to import this image (plus 256 MB reserve).'}
    $id=[Guid]::NewGuid().ToString('N')
    $staging=Join-Path $container ('incomplete-'+$id)
    $complete=Join-Path $container ('majin-'+$id)
    try {
        $Image.Extract($staging,$Progress)
        $validated=Resolve-MajinGameData -Path $staging -WithEdition
        if ($validated.Edition -cne $Image.Details.Edition) {throw 'The extracted edition differs from the inspected disc.'}
        Move-Item -LiteralPath $staging -Destination $complete
        return (Save-MajinGameDataPath -Path $complete -ProjectRoot $ProjectRoot -Configuration $Configuration)
    } catch {
        throw "Import did not complete: $($_.Exception.Message) Previous settings and saves are unchanged. Partial files, if any, remain in $staging"
    }
}
