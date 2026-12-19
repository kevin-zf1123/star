$ErrorActionPreference='Stop'
if (-not $project) { $project=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path }
$python=Join-Path $project '.deps/python/Scripts/python.exe'
if (!(Test-Path -LiteralPath $python)) { & (Join-Path $project 'tools/windows/setup.ps1') }
$env:PYTHONUTF8='1'
$env:VSLANG='1033'
$vswhere='C:/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio C++ tools not found.' }
$devcmd=Join-Path $vs 'Common7/Tools/VsDevCmd.bat'
$command='"'+$devcmd+'" -no_logo -arch=x64 -host_arch=x64 >nul && set'
& cmd.exe /s /c $command | ForEach-Object {
    if ($_ -match '^(PATH|INCLUDE|LIB|LIBPATH|VCToolsRedistDir|VCToolsInstallDir|VSINSTALLDIR|WindowsSdkDir|WindowsSDKVersion|UniversalCRTSdkDir|UCRTVersion)=(.*)$') {
        [Environment]::SetEnvironmentVariable($matches[1],$matches[2],'Process')
    }
}
if ($LASTEXITCODE -ne 0) { throw 'Failed to enter the Visual Studio x64 developer environment.' }
$llvm=Join-Path $vs 'VC/Tools/Llvm/x64/bin'
$env:PATH=(Split-Path -Parent $python)+';'+$llvm+';'+$env:PATH
if (!(Get-Command clang-cl -ErrorAction SilentlyContinue)) { throw 'Install the x64 LLVM tools in Visual Studio.' }
$env:CC='clang-cl'
$env:CXX='clang-cl'
$build=Join-Path $project 'build/ci-desktop'
$arguments=@((Join-Path $project 'tools/ci/build.py'),'desktop','--test','--directory',$build,'--jobs',8)
if ($env:STAR_SHADERS) {
    $arguments+=@('--shaders',(Resolve-Path -LiteralPath $env:STAR_SHADERS).Path)
} elseif (!(Get-Command glslangValidator,glslang -ErrorAction SilentlyContinue)) {
    throw 'Install glslangValidator or set STAR_SHADERS to the directory of compiled SPIR-V files.'
}
if ($packageSTAR) { $arguments+='--package' }
# Keep Visual Studio compiler discovery out of non-ASCII checkout paths.
Push-Location $env:TEMP
try {
    & $python @arguments
    if ($LASTEXITCODE -ne 0) { throw ('STAR Windows build failed: '+$LASTEXITCODE) }
} finally {
    Pop-Location
}
Write-Output ('WINDOWS_BUILD_AND_TEST_OK '+$build)
