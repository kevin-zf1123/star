param(
    [string]$Project = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path,
    [string]$BuildDirectory,
    [string]$TempDirectory
)
$ErrorActionPreference = 'Stop'
$env:VSLANG = '1033'
$Project = (Resolve-Path $Project).Path
$vs = & 'C:/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe' -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio C++ tools not found.' }
$devcmd = Join-Path $vs 'Common7/Tools/VsDevCmd.bat'
$command = '"' + $devcmd + '" -no_logo -arch=x64 -host_arch=x64 >nul && set'
& cmd.exe /s /c $command | ForEach-Object {
    if ($_ -match '^(PATH|INCLUDE|LIB|LIBPATH|VCToolsInstallDir|VSINSTALLDIR|WindowsSdkDir|WindowsSDKVersion|UniversalCRTSdkDir|UCRTVersion)=(.*)$') {
        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
    }
}
if ($LASTEXITCODE -ne 0) { throw 'Failed to enter the Visual Studio x64 developer environment.' }
$env:PATH = (Join-Path $vs 'VC/Tools/Llvm/x64/bin') + ';' + $env:PATH
$clang = Get-Command clang-cl.exe -CommandType Application -ErrorAction Stop
$cmake = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
$ctest = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/ctest.exe'
$env:PATH = (Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja') + ';' + $env:PATH
if (!$env:STUDIO_SDK_PREFIX) { $env:STUDIO_SDK_PREFIX = Join-Path $Project 'build/ci-desktop/sdk' }
if (!$BuildDirectory) { $BuildDirectory = Join-Path $Project 'build/windows-score-cli-contracts' }
New-Item -ItemType Directory -Force -Path $BuildDirectory | Out-Null
$BuildDirectory = (Resolve-Path $BuildDirectory).Path
if ($TempDirectory) {
    New-Item -ItemType Directory -Force -Path $TempDirectory | Out-Null
    $env:TEMP = (Resolve-Path $TempDirectory).Path
    $env:TMP = $env:TEMP
}
$options = @(
    '-DCMAKE_BUILD_TYPE=RelWithDebInfo', '-DRETAS_BUILD_STUDIO=OFF', '-DSTAR_PLATFORM_TEXT=OFF',
    '-DPAINTMAN_BUILD_TESTS=ON', "-DCMAKE_PREFIX_PATH=$env:STUDIO_SDK_PREFIX",
    "-DCMAKE_C_COMPILER=$($clang.Source)", "-DCMAKE_CXX_COMPILER=$($clang.Source)"
)
$zlib = Join-Path $env:STUDIO_SDK_PREFIX 'lib/zlibstatic.lib'
if (Test-Path -LiteralPath $zlib) {
    $options += @("-DZLIB_LIBRARY=$zlib", "-DZLIB_INCLUDE_DIR=$env:STUDIO_SDK_PREFIX/include")
}
# Avoid VS CMake compiler discovery from a non-ASCII SSH working directory.
Push-Location $env:TEMP
try {
    & $cmake -S $Project -B $BuildDirectory -G Ninja @options
    if ($LASTEXITCODE -ne 0) { throw 'Production Score CLI configure failed.' }
    $targets = @('paintman_process', 'paintman_score_sound_contracts', 'paintman_score_sound_process_cli_contracts', 'paintman_score_document_contracts', 'paintman_document_history_contracts', 'paintman_plane_operation_contracts', 'paintman_vector_path_fill_builder_contracts', 'paintman_vector_face_archive_contracts', 'paintman_vector_exact_integer_contracts')
    $log = Join-Path $BuildDirectory 'score-cli-build.log'
    & $cmake --build $BuildDirectory --target @targets --parallel 8 *> $log
    if ($LASTEXITCODE -ne 0) {
        Get-Content $log | Select-String 'FAILED:|error C|error:|fatal error|error LNK|ninja:' | ForEach-Object { $_.Line }
        throw ('Production Score CLI build failed; see ' + $log)
    }
    & $ctest --test-dir $BuildDirectory --output-on-failure -V -R '^paintman_(score_sound|score_sound_process_cli|score_document|document_history|plane_operation|vector_path_fill_builder|vector_face_archive|vector_exact_integer)_contracts$'
    if ($LASTEXITCODE -ne 0) { throw 'Production Score CLI contracts failed.' }
    Write-Output 'WINDOWS_SCORE_PRODUCTION_CLI_OK'
} finally {
    Pop-Location
}
