$vswhere='C:/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio C++ tools not found.' }
$devcmd=Join-Path $vs 'Common7/Tools/VsDevCmd.bat'
$command='"'+$devcmd+'" -no_logo -arch=x64 -host_arch=x64 >nul && set'
& cmd.exe /s /c $command | ForEach-Object {
    if ($_ -match '^(PATH|INCLUDE|LIB|LIBPATH|VCToolsInstallDir|VSINSTALLDIR|WindowsSdkDir|WindowsSDKVersion|UniversalCRTSdkDir|UCRTVersion)=(.*)$') {
        [Environment]::SetEnvironmentVariable($matches[1],$matches[2],'Process')
    }
}
$buildTemp='C:/Users/Public/retas_codex_ascii/rebuild/tmp'
New-Item -ItemType Directory -Force -Path $buildTemp | Out-Null
$env:TEMP=$buildTemp
$env:TMP=$buildTemp
$cmake=Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
$ctest=Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/ctest.exe'
$ninja=Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja'
$env:PATH=$ninja+';'+$env:PATH
$env:PAINTMAN_QT_ROOT='C:/Users/Public/retas_codex_ascii/rebuild/Qt/6.9.1/msvc2022_64'
$env:PATH=(Join-Path $env:PAINTMAN_QT_ROOT 'bin')+';'+$env:PATH
# VS-bundled CMake crashes during compiler discovery when this SSH session's
# working directory contains Chinese characters. Explicit source/build paths
# work, so keep both the checkout and build output in their requested location.
Set-Location $buildTemp
$build=Join-Path $project 'build/windows-msvc-x64'
& $cmake -S $project --preset windows-msvc-x64
if ($LASTEXITCODE -ne 0) { throw ('Configure failed: '+$LASTEXITCODE) }
& $cmake --build $build --parallel 8
if ($LASTEXITCODE -ne 0) { throw ('Build failed: '+$LASTEXITCODE) }
& $ctest --test-dir $build -R '^paintman_' --output-on-failure
if ($LASTEXITCODE -ne 0) { throw ('Contract tests failed: '+$LASTEXITCODE) }
Write-Output 'WINDOWS_BUILD_AND_TEST_OK'
