@echo off
setlocal enabledelayedexpansion

REM ============================================================
REM  mod_loader build
REM  Sets INCLUDE / LIB / PATH directly instead of calling vcvars64.bat,
REM  which fails when the inherited PATH is long.
REM ============================================================

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "BUILD=%ROOT%\build"
set "OBJ=%BUILD%\obj"

REM ---- locate MSVC ----
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "!VSWHERE!" (
    echo [ERROR] vswhere.exe not found. Visual Studio 2022 required.
    exit /b 1
)

set "VSPATH="
for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
    echo [ERROR] No MSVC x64 toolset found.
    exit /b 1
)

set "MSVCROOT="
for /d %%d in ("!VSPATH!\VC\Tools\MSVC\*") do set "MSVCROOT=%%~fd"
if not defined MSVCROOT (
    echo [ERROR] No MSVC toolset dir under !VSPATH!\VC\Tools\MSVC
    exit /b 1
)

REM ---- locate Windows SDK ----
set "SDKROOT=!ProgramFiles(x86)!\Windows Kits\10"
if not exist "!SDKROOT!" (
    echo [ERROR] Windows SDK root not found: !SDKROOT!
    exit /b 1
)

set "SDKINC="
for /d %%d in ("!SDKROOT!\Include\10.*") do set "SDKINC=%%~fd"
if not defined SDKINC (
    echo [ERROR] No Windows SDK version dir under !SDKROOT!\Include
    exit /b 1
)
for %%p in ("!SDKINC!") do set "SDKVER=%%~nxp"

set "SDKLIB=!SDKROOT!\Lib\!SDKVER!"

if not exist "!MSVCROOT!\include" (
    echo [ERROR] MSVC include missing: !MSVCROOT!\include
    exit /b 1
)
if not exist "!SDKINC!\ucrt" (
    echo [ERROR] SDK ucrt include missing: !SDKINC!\ucrt
    exit /b 1
)
if not exist "!SDKLIB!\ucrt\x64" (
    echo [ERROR] SDK ucrt lib missing: !SDKLIB!\ucrt\x64
    exit /b 1
)

echo [1/4] MSVC = !MSVCROOT!
echo       SDK  = !SDKINC!

REM ---- toolchain environment (replaces vcvars64) ----
set "PATH=!MSVCROOT!\bin\Hostx64\x64;!SDKROOT!\bin\!SDKVER!\x64;!PATH!"
set "INCLUDE=!MSVCROOT!\include;!SDKINC!\ucrt;!SDKINC!\um;!SDKINC!\shared;!SDKINC!\winrt"
set "LIB=!MSVCROOT!\lib\x64;!SDKLIB!\ucrt\x64;!SDKLIB!\um\x64"

if not exist "!BUILD!" mkdir "!BUILD!"
if not exist "!OBJ!" mkdir "!OBJ!"

set "CFLAGS=/nologo /O2 /MT /W4 /GS- /utf-8 /DUNICODE /D_UNICODE"

REM ---- generate linker /EXPORT alias list ----
echo [2/4] Generating export alias list
powershell -NoProfile -ExecutionPolicy Bypass -File "!ROOT!\scripts\gen_exports.ps1" -OutFile "!OBJ!\exports.txt"
if errorlevel 1 (
    echo [ERROR] export list generation failed.
    exit /b 1
)
set /p EXPORTARGS=<"!OBJ!\exports.txt"
if not defined EXPORTARGS (
    echo [ERROR] export list empty.
    exit /b 1
)

REM ---- compile loader ----
echo [3/4] Compiling loader
cl %CFLAGS% /LD /Fo"!OBJ!\\" ^
   "!ROOT!\src\loader.c" "!ROOT!\src\log.c" "!ROOT!\src\version_proxy.c" ^
   /link %EXPORTARGS% user32.lib /OUT:"!BUILD!\version.dll" /RELEASE
if errorlevel 1 (
    echo [ERROR] loader compile failed.
    exit /b 1
)

REM ---- compile probe ----
echo [4/4] Compiling probe.dll
cl %CFLAGS% /LD /Fo"!OBJ!\\" "!ROOT!\probe\probe.c" /link /OUT:"!BUILD!\probe.dll" /RELEASE
if errorlevel 1 (
    echo [ERROR] probe compile failed.
    exit /b 1
)

cl %CFLAGS% /LD /Fo"!OBJ!\\" "!ROOT!\probe\crashprobe.c" /link /OUT:"!BUILD!\crashprobe.dll" /RELEASE
if errorlevel 1 (
    echo [ERROR] crashprobe compile failed.
    exit /b 1
)

REM ---- compile offline verifier ----
echo [4/4] Compiling host.exe
cl %CFLAGS% /Fo"!OBJ!\\" "!ROOT!\test\host.c" /link /OUT:"!BUILD!\host.exe" /RELEASE
if errorlevel 1 (
    echo [ERROR] host compile failed.
    exit /b 1
)

REM ---- compile br_space_limit plugin (放到 br_map_expand 的 plugins 目录) ----
echo [5/5] Compiling br_space_limit.dll
if not exist "!ROOT!\plugins\br_space_limit" (
    echo [ERROR] plugins\br_space_limit not found.
    exit /b 1
)
cl %CFLAGS% /LD /Fo"!OBJ!\\" "!ROOT!\plugins\br_space_limit\br_space_limit.c" ^
   /link /OUT:"!BUILD!\br_space_limit.dll" /RELEASE
if errorlevel 1 (
    echo [ERROR] br_space_limit compile failed.
    exit /b 1
)



REM ---- compile br_space_probe plugin (只读探针，验证补丁状态) ----
echo [6/6] Compiling br_space_probe.dll
if not exist "!ROOT!\plugins\br_space_probe" (
    echo [ERROR] plugins\br_space_probe not found.
    exit /b 1
)
cl %CFLAGS% /LD /Fo"!OBJ!\\" "!ROOT!\plugins\br_space_probe\br_space_probe.c" ^
   /link /OUT:"!BUILD!\br_space_probe.dll" /RELEASE
if errorlevel 1 (
    echo [ERROR] br_space_probe compile failed.
    exit /b 1
)



echo.
echo [OK] Build finished:
echo      !BUILD!\version.dll
echo      !BUILD!\probe.dll
echo      !BUILD!\crashprobe.dll
echo      !BUILD!\host.exe
echo      !BUILD!\br_space_limit.dll
echo      !BUILD!\br_space_probe.dll
echo.
echo Next: "!BUILD!\host.exe" "!BUILD!\version.dll"
endlocal
exit /b 0
