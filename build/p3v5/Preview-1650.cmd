@echo off
setlocal
cd /d "%~dp0" || exit /b 1
set "RUNTIME=%USERPROFILE%\.cache\codex-runtimes\codex-primary-runtime\dependencies\python"
if exist "%RUNTIME%\python.exe" set "PATH=%RUNTIME%;%PATH%"
python -B run.py --interactive 1650
if errorlevel 1 pause
