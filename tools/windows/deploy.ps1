$qt='C:/Users/Public/retas_codex_ascii/rebuild/Qt/6.9.1/msvc2022_64'
$dest=Join-Path $project 'dist/windows'
New-Item -ItemType Directory -Force -Path $dest | Out-Null
$env:TEMP='C:/Users/Public/retas_codex_ascii/rebuild/tmp'
$env:TMP=$env:TEMP
New-Item -ItemType Directory -Force -Path $env:TEMP | Out-Null
Set-Location $env:TEMP
$env:PATH=(Join-Path $qt 'bin')+';'+$env:PATH
Copy-Item (Join-Path $project 'build/windows-msvc-x64/PaintMan.exe') $dest -Force
& (Join-Path $qt 'bin/windeployqt.exe') --release --no-compiler-runtime --no-system-dxc-compiler --no-translations --dir $dest (Join-Path $dest 'PaintMan.exe')
if ($LASTEXITCODE -ne 0) { throw ('Deployment failed: '+$LASTEXITCODE) }
$vswhere='C:/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio C++ runtime not found.' }
$redistVersion=(Get-Content (Join-Path $vs 'VC/Auxiliary/Build/Microsoft.VCRedistVersion.default.txt')).Trim()
$crt=Join-Path $vs ('VC/Redist/MSVC/'+$redistVersion+'/x64/Microsoft.VC143.CRT')
Copy-Item (Join-Path $crt '*.dll') $dest -Force
Set-Content -Encoding ASCII (Join-Path $dest 'qt.conf') '[Paths]', 'Prefix=.', 'Plugins=.', 'Translations=translations'
New-Item -ItemType Directory -Force -Path (Join-Path $dest 'translations') | Out-Null
Copy-Item (Join-Path $qt 'translations/qtbase_zh_CN.qm') (Join-Path $dest 'translations') -Force
$probe=Join-Path $dest 'paintman_canvas_contracts.exe'
Copy-Item (Join-Path $project 'build/windows-msvc-x64/paintman_canvas_contracts.exe') $probe -Force
Copy-Item (Join-Path $qt 'plugins/platforms/qoffscreen.dll') (Join-Path $dest 'platforms') -Force
# Exercise the actual deployed DLLs and plugins with development Qt removed
# from process search paths. A failed test leaves its executable for diagnosis.
$env:PATH=$dest+';C:/Windows/System32;C:/Windows'
Remove-Item Env:QT_PLUGIN_PATH -ErrorAction SilentlyContinue
Remove-Item Env:QT_QPA_PLATFORM_PLUGIN_PATH -ErrorAction SilentlyContinue
$env:TEMP='C:/Users/Public/retas_codex_ascii/rebuild/tmp'
$env:TMP=$env:TEMP
Set-Location $env:TEMP
& $probe -platform offscreen
if ($LASTEXITCODE -ne 0) { throw ('Deployed canvas contracts failed: '+$LASTEXITCODE) }
Remove-Item $probe
Write-Output ('WINDOWS_DEPLOYED '+$dest)
