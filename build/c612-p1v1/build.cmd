@echo off
setlocal
cd /d "%~dp0..\..\toolchain\edk2"
set "PACKAGES_PATH=%~dp0.;%~dp0..\c612-p2v1"
set "NASM_PREFIX=%LOCALAPPDATA%\bin\NASM\"
set "PYTHON_COMMAND=python"
set "IASL_PREFIX=%CD%\..\"
if exist BaseTools\Bin\Win32\GenFw.exe set "EDK_TOOLS_BIN=%CD%\BaseTools\Bin\Win32"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x86
if /i "%1"=="tools" (
 call edksetup.bat Rebuild VS2022
 exit /b
)
call edksetup.bat VS2022
call build -p ProbePkg/Probe.dsc -a X64 -t VS2022 -b RELEASE -n 4 %*
exit /b %errorlevel%
