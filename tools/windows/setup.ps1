$ErrorActionPreference='Stop'
if (-not $project) { $project=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path }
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
& $python -m pip install --disable-pip-version-check 'cmake==4.1.3' 'ninja==1.13.0' 'msgpack==1.2.2'
if ($LASTEXITCODE -ne 0) { throw 'STAR build environment setup failed.' }
Write-Output ('STAR_PYTHON '+$python)
