@echo off
setlocal
echo STAR compatibility session - no personal settings or session recovery.
echo Save your work explicitly.
start "" "%~dp0STAR.exe" --compatibility
