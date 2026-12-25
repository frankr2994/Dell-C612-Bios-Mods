@echo off
cd /d "%~dp0"
python.exe -I "Read-SMBIOS.py"
if errorlevel 1 echo Capture failed. Check the error above and that Python 3 is available.
if /i not "%~1"=="--no-pause" pause
