param(
    [string]$Project = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path,
    [string]$BuildDirectory,
    [string]$TempDirectory
)
$ErrorActionPreference = 'Stop'
$vswhere = 'C:/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio C++ tools not found.' }
$devcmd = Join-Path $vs 'Common7/Tools/VsDevCmd.bat'
$command = '"' + $devcmd + '" -no_logo -arch=x64 -host_arch=x64 >nul && set'
& cmd.exe /s /c $command | ForEach-Object {
    if ($_ -match '^(PATH|INCLUDE|LIB|LIBPATH|VCToolsInstallDir|VSINSTALLDIR|WindowsSdkDir|WindowsSDKVersion|UniversalCRTSdkDir|UCRTVersion)=(.*)$') {
        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
    }
}
if (!$BuildDirectory) { $BuildDirectory = Join-Path $Project 'build/windows-score-contracts' }
New-Item -ItemType Directory -Force -Path $BuildDirectory | Out-Null
$BuildDirectory = (Resolve-Path $BuildDirectory).Path
if ($TempDirectory) {
    New-Item -ItemType Directory -Force -Path $TempDirectory | Out-Null
    $env:TEMP = (Resolve-Path $TempDirectory).Path
    $env:TMP = $env:TEMP
}
Push-Location $BuildDirectory
try {
    # Compile the production Score and storage sources without unrelated raster,
    # UI or BatchSet objects. No filesystem helpers are replaced by test doubles.
    $sources = @('src/workflow/score.cpp', 'src/io/score/score.cpp', 'src/io/score/score_objects.cpp', 'src/io/score/score_sound.cpp', 'src/io/score/score_sound_path.cpp', 'src/io/file.cpp')
    $objects = @()
    $flags = @('/nologo', '/std:c++latest', '/Zc:__cplusplus', '/utf-8', '/EHsc', '/O2', '/MD', '/fp:strict', ('/I' + (Join-Path $Project 'include')))
    foreach ($source in $sources) {
        $object = Join-Path $BuildDirectory ($source.Replace('/', '_').Replace('.cpp', '.obj'))
        & cl.exe @flags /c (Join-Path $Project $source) ('/Fo' + $object)
        if ($LASTEXITCODE -ne 0) { throw ('Score source compile failed: ' + $source) }
        $objects += $object
    }
    foreach ($contract in @('score_sound', 'score_document')) {
        $executable = Join-Path $BuildDirectory ('paintman_' + $contract + '_contracts.exe')
        & cl.exe @flags (Join-Path $Project ('tests/' + $contract + '_contracts.cpp')) @objects ('/Fe' + $executable) ('/Fo' + (Join-Path $BuildDirectory ($contract + '.obj')))
        if ($LASTEXITCODE -ne 0) { throw ('Score contract link failed: ' + $contract) }
        & $executable
        if ($LASTEXITCODE -ne 0) { throw ('Score contract failed: ' + $contract) }
    }
    Write-Output 'WINDOWS_SCORE_CONTRACTS_OK'
} finally {
    Pop-Location
}
