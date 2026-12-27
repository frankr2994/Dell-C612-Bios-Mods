@echo off
setlocal
cd /d "%~dp0" || exit /b 1
python run.py --interactive unlocked
if errorlevel 1 pause
