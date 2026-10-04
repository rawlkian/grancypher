@echo off
setlocal
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0Test-GrancypherEnvironment.ps1" %*
set "checkExitCode=%errorlevel%"
echo.
pause
exit /b %checkExitCode%
