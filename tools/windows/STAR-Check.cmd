@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "TESTDIR=%TEMP%\STAR-check-%RANDOM%-%RANDOM%"
mkdir "%TESTDIR%" 2>nul
if errorlevel 1 (
    echo Cannot create a diagnostic folder in TEMP. Check its permissions.
    pause
    exit /b 1
)
set "REPORT=%TESTDIR%\STAR-report.txt"
echo STAR startup check. No drawing is sent or saved.>"%REPORT%"
echo Running the built-in sample in different modes. Each window will close automatically.
echo Local report: "%REPORT%"
call :run standard
call :run no-glass --no-glass
call :run no-prefetch --no-prefetch
call :run fresh --fresh-profile
call :run cpu --cpu-exposures
call :run isolated --compatibility
type "%REPORT%"
if not defined STAR_CHECK_QUIET start "" "%SystemRoot%\System32\notepad.exe" "%REPORT%"
exit /b 0
:run
set "TRACE=%TESTDIR%\%1.txt"
echo.>>"%REPORT%"
echo [%1]>>"%REPORT%"
echo Starting %1...
start "" /wait "%~dp0STAR.exe" --diagnostics "%TRACE%" --check-startup %2
if errorlevel 1 (set "STATUS=failed") else (set "STATUS=success")
if defined ERRORLEVEL set "STATUS=%ERRORLEVEL%"
if exist "%TRACE%" type "%TRACE%">>"%REPORT%"
echo Process %STATUS%>>"%REPORT%"
exit /b 0
