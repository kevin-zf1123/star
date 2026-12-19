$ErrorActionPreference='Stop'
if (-not $project) { $project=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path }
$packageSTAR=$true
try {
    & (Join-Path $project 'tools/windows/build.ps1')
} finally {
    $packageSTAR=$false
}
Write-Output ('WINDOWS_DEPLOYED '+(Join-Path $project 'build/ci-desktop/artifacts'))
