$deps=Join-Path $project '.deps'
$env:PYTHONIOENCODING='utf-8'
New-Item -ItemType Directory -Force -Path $deps | Out-Null
$python=Join-Path $deps 'python/Scripts/python.exe'
if (!(Test-Path $python)) {
    $launcher=Get-Command py -ErrorAction SilentlyContinue
    if ($launcher) {
        & $launcher.Source -3 -m venv (Join-Path $deps 'python')
    } else {
        $launcher=Get-Command python -ErrorAction Stop
        & $launcher.Source -m venv (Join-Path $deps 'python')
    }
    if ($LASTEXITCODE -ne 0) { throw 'Python environment creation failed.' }
}
& $python -m pip install --disable-pip-version-check 'aqtinstall==3.3.0'
if ($LASTEXITCODE -ne 0) { throw 'aqtinstall setup failed.' }
$qtRoot='C:/Users/Public/retas_codex_ascii/rebuild/Qt'
$qt=Join-Path $qtRoot '6.9.1/msvc2022_64'
if (!(Test-Path (Join-Path $qt 'plugins/imageformats/qtiff.dll')) -or
    !(Test-Path (Join-Path $qt 'translations/qtbase_zh_CN.qm'))) {
    & $python -m aqt install-qt windows desktop 6.9.1 win64_msvc2022_64 --archives qtbase qtsvg qttranslations --modules qtimageformats --outputdir $qtRoot
    if ($LASTEXITCODE -ne 0) { throw 'Qt installation failed.' }
}
Write-Output ('QT_READY '+$qt)
