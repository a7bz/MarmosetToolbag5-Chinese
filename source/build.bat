@echo off
rem Build Toolbag 5 Chinese runtime DLL and launcher.
rem Requires a Visual Studio C++ x64 toolchain (2022, 2026 or Build Tools).
rem Output: build\out
setlocal enabledelayedexpansion

set ROOT=%~dp0..
set OUT=%ROOT%\build\out
set OBJ=%ROOT%\build\obj

if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OBJ%" mkdir "%OBJ%"

rem --- Locate vcvars64.bat -------------------------------------------------
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set VCVARS=

if not exist "%VSWHERE%" goto try_known

for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
  if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
)

:try_known
if not defined VCVARS (
  for %%P in (
    "%ProgramFiles%\Microsoft Visual Studio\18\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
    "%ProgramFiles%\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvars64.bat"
    "%ProgramFiles%\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
    "%ProgramFiles%\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    "%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
    "%ProgramFiles%\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
    "%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    "%ProgramFiles%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
  ) do (
    if not defined VCVARS if exist %%P set "VCVARS=%%~P"
  )
)

if not defined VCVARS (
  echo [ERROR] vcvars64.bat not found.
  echo         Install Visual Studio with the "Desktop development with C++" workload,
  echo         or run this script from a "x64 Native Tools Command Prompt".
  exit /b 1
)

echo Using %VCVARS%
call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

rem /guard:cf is required: the injected DLL rewrites IAT slots, and Toolbag's
rem executable is built with Control Flow Guard. Without /guard:cf the loader
rem would not register our hook functions as valid indirect-call targets, and
rem the host would abort the process on the first hijacked call.
set CFLAGS=/nologo /utf-8 /std:c++20 /EHsc /O2 /W4 /MT /guard:cf /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00
set LIBS=user32.lib shell32.lib

echo [1/2] Building Toolbag5ChineseRuntime.dll
cl %CFLAGS% /LD "%ROOT%\source\dllmain.cpp" "%ROOT%\source\payload.cpp" "%ROOT%\source\image_patch.cpp" "%ROOT%\source\file_redirect.cpp" "%ROOT%\source\log.cpp" /Fo"%OBJ%\\" /Fe"%OUT%\Toolbag5ChineseRuntime.dll" /link %LIBS% /DLL /guard:cf
if errorlevel 1 goto fail

echo [2/2] Building Toolbag5ChineseLauncher.exe
cl %CFLAGS% "%ROOT%\source\launcher.cpp" /Fo"%OBJ%\\" /Fe"%OUT%\Toolbag5ChineseLauncher.exe" /link %LIBS% /SUBSYSTEM:WINDOWS /guard:cf
if errorlevel 1 goto fail

echo.
echo Build OK: %OUT%
dir /b "%OUT%"
exit /b 0

:fail
echo.
echo [FAILED]
exit /b 1
