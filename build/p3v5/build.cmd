@echo off
setlocal
set "TOOLS=%~dp0..\..\toolchain"
if not exist "%TOOLS%\edk2\edksetup.bat" set "TOOLS=%~dp0..\..\..\..\toolchain"
cd /d "%TOOLS%\edk2" || exit /b 1
set "PACKAGES_PATH=%~dp0.;%~dp0generated"
set "NASM_PREFIX=%LOCALAPPDATA%\bin\NASM\"
set "PYTHON_COMMAND=python"
set "IASL_PREFIX=%CD%\..\"
if exist BaseTools\Bin\Win32\GenFw.exe set "EDK_TOOLS_BIN=%CD%\BaseTools\Bin\Win32"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x86
call edksetup.bat VS2022
call build -p GuiPkg/GuiPkg.dsc -a X64 -t VS2022 -b RELEASE -n 4 %*
exit /b %errorlevel%
