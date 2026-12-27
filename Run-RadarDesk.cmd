@echo off
rem SPDX-License-Identifier: MIT
rem No execution-policy bypass, elevation, installer or network operation.
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -File "%~dp0Run-RadarDesk.ps1" -PromptIfMissing
if errorlevel 1 (
  echo.
  echo RadarDesk did not start. Open WINDOWS-LAUNCH.md for instructions.
  pause
  exit /b 1
)
