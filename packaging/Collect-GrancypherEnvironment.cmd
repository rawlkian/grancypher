@echo off
setlocal
set "collectorShell=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if exist "%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe" set "collectorShell=%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
"%collectorShell%" -NoProfile -ExecutionPolicy Bypass -File "%~dp0Collect-GrancypherEnvironment.ps1" %*
set "collectorExit=%errorlevel%"
echo.
pause
exit /b %collectorExit%
