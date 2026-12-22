@echo off
setlocal
set "ROOT=%~dp0..\.."
set "WORKSPACE=%ROOT%\toolchain\edk2"
set "PACKAGES_PATH=%~dp0.;%~dp0..\c612-p2v2"
set "EDK_TOOLS_PATH=%WORKSPACE%\BaseTools"
set "NASM_PREFIX=%LOCALAPPDATA%\bin\NASM\"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b %errorlevel%
cd /d "%WORKSPACE%"
call edksetup.bat >nul
if errorlevel 1 exit /b %errorlevel%
build -a X64 -t VS2022 -b RELEASE -p DxePkg/DxePkg.dsc %*
exit /b %errorlevel%
