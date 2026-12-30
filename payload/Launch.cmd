@echo off
setlocal
set "PSModulePath=%SystemRoot%\System32\WindowsPowerShell\v1.0\Modules"
if /I "%~1"=="-CheckOnly" (
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Launch.ps1" -CheckOnly
  if errorlevel 1 exit /b 1
  exit /b 0
)
if exist "%~dp0ui\Tarnished.exe" (
  start "" /D "%~dp0" "%~dp0ui\Tarnished.exe"
  if errorlevel 1 exit /b 1
  exit /b 0
)
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Launch.ps1"
if errorlevel 1 pause
endlocal
