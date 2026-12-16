@echo off
rem ============================================================================
rem  build_luajit.bat - Build LuaJIT static lib lua51.lib (+ buildvm headers)
rem  Source: OpenResty LuaJIT2 (openresty/luajit2, v2.1-agentzh), Lua 5.1 ABI
rem
rem  Locates VS via vswhere + VsDevCmd automatically. Detailed output goes to
rem  build_luajit.log (check its tail if build fails).
rem
rem  Usage:
rem    build_luajit.bat             default x64; skip if lua51.lib exists
rem    build_luajit.bat x86|Win32   build 32-bit lua51_x86.lib
rem    build_luajit.bat force       force rebuild x64
rem    build_luajit.bat x86 force   force rebuild 32-bit
rem
rem  Outputs: lua51.lib (x64) / lua51_x86.lib (x86),
rem           lj_bcdef.h/lj_ffdef.h/lj_libdef.h/lj_recdef.h/lj_folddef.h,
rem           jit\vmdef.lua, host\buildvm_arch.h (intermediate, deletable)
rem ============================================================================
setlocal EnableDelayedExpansion

cd /d "%~dp0"
set "LOG=build_luajit.log"

set "ARCH=x64"
set "FORCE="
for %%a in (%*) do (
    if /i "%%a"=="x86"   set "ARCH=x86"
    if /i "%%a"=="win32" set "ARCH=x86"
    if /i "%%a"=="x64"   set "ARCH=x64"
    if /i "%%a"=="force" set "FORCE=1"
)
if /i "%ARCH%"=="x86" ( set "LIBNAME=lua51_x86.lib" ) else ( set "LIBNAME=lua51.lib" )

rem Skip if already built and not forced
if not defined FORCE (
    if exist "%LIBNAME%" (
        echo [build_luajit] %LIBNAME% already exists, skip. Use force to rebuild.
        exit /b 0
    )
)

rem ---------------------------------------------------------------------------
rem Locate VS install dir via vswhere, then init the target-arch toolchain.
rem cl architecture MUST match the dasc (vm_x64 / vm_x86), otherwise
rem conditional struct members (CCallState.nfpr under LJ_TARGET_X64) go
rem missing. Do NOT rely on an existing INCLUDE from the caller.
rem ---------------------------------------------------------------------------
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
)
if not exist "%VSWHERE%" (
    echo [build_luajit] vswhere not found. Run from a VS Developer Command Prompt.
    exit /b 1
)

rem Query install path (set /p reads first line; avoids for /f parsing pitfalls)
"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > vsinst.tmp 2>nul
set /p VSINSTALL=<vsinst.tmp
del vsinst.tmp 2>nul

if not defined VSINSTALL (
    echo [build_luajit] Visual Studio C++ toolset not found.
    exit /b 1
)

if /i "%ARCH%"=="x86" (
    call "%VSINSTALL%\Common7\Tools\VsDevCmd.bat" -arch=x86 -host_arch=x86 >nul 2>&1
) else (
    call "%VSINSTALL%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul 2>&1
)
if errorlevel 1 (
    echo [build_luajit] VsDevCmd initialization failed.
    exit /b 1
)

:BUILD
echo [build_luajit] Building LuaJIT static lib [%ARCH%] ... log: %LOG%
> "%LOG%" echo === build_luajit %ARCH% ===

rem ---- 0) Clean old generated files ----
del /q host\buildvm_arch.h lj_vm.obj lj_bcdef.h lj_ffdef.h lj_libdef.h lj_recdef.h lj_folddef.h luajit_relver.txt jit\vmdef.lua minilua.exe buildvm.exe *.obj 2>nul

rem ---- 1) Compile minilua (host tool) ----
cl /nologo /c /O2 /W3 /D_CRT_SECURE_NO_DEPRECATE host\minilua.c >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR
link /nologo /out:minilua.exe minilua.obj >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR

rem ---- 2) dynasm: generate buildvm_arch.h (arch specific) ----
if /i "%ARCH%"=="x86" (
    minilua dynasm\dynasm.lua -LN -D WIN -D JIT -D FFI -D ENDIAN_LE -D FPU -o host\buildvm_arch.h vm_x86.dasc >> "%LOG%" 2>&1
) else (
    minilua dynasm\dynasm.lua -LN -D WIN -D JIT -D FFI -D ENDIAN_LE -D FPU -D P64 -o host\buildvm_arch.h vm_x64.dasc >> "%LOG%" 2>&1
)
if errorlevel 1 goto :ERR

rem ---- 3) Version header ----
if exist ".relver" (
    type .relver > luajit_relver.txt
) else (
    type ..\.relver > luajit_relver.txt 2>> "%LOG%"
)
minilua host\genversion.lua >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR

rem ---- 4) Compile buildvm ----
cl /nologo /c /O2 /W3 /D_CRT_SECURE_NO_DEPRECATE /I "." /I dynasm host\buildvm.c host\buildvm_asm.c host\buildvm_fold.c host\buildvm_lib.c host\buildvm_peobj.c >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR
link /nologo /out:buildvm.exe buildvm*.obj >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR

rem ---- 5) buildvm: generate VM object + pre-generated headers ----
set "ALL_LIB=lib_base.c lib_math.c lib_bit.c lib_string.c lib_table.c lib_io.c lib_os.c lib_package.c lib_debug.c lib_jit.c lib_ffi.c lib_buffer.c"
buildvm -m peobj -o lj_vm.obj >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR
buildvm -m bcdef -o lj_bcdef.h %ALL_LIB% >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR
buildvm -m ffdef -o lj_ffdef.h %ALL_LIB% >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR
buildvm -m libdef -o lj_libdef.h %ALL_LIB% >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR
buildvm -m recdef -o lj_recdef.h %ALL_LIB% >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR
buildvm -m vmdef -o jit\vmdef.lua %ALL_LIB% >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR
buildvm -m folddef -o lj_folddef.h lj_opt_fold.c >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR

rem ---- 6) Compile ljamalg.c (amalgamated core+libs) + pack lua51.lib ----
if /i "%ARCH%"=="x86" (
    cl /nologo /c /O2 /W3 /D_CRT_SECURE_NO_DEPRECATE /arch:SSE2 ljamalg.c >> "%LOG%" 2>&1
) else (
    cl /nologo /c /O2 /W3 /D_CRT_SECURE_NO_DEPRECATE ljamalg.c >> "%LOG%" 2>&1
)
if errorlevel 1 goto :ERR
lib /nologo /out:%LIBNAME% ljamalg.obj lj_vm.obj >> "%LOG%" 2>&1
if errorlevel 1 goto :ERR

rem ---- Clean intermediates (keep lua51.lib, headers, log) ----
del /q minilua.exe minilua.obj buildvm.exe buildvm*.obj ljamalg.obj 2>nul
del /q host\buildvm_arch.h 2>nul

echo [build_luajit] Done: %LIBNAME% (%ARCH%) generated.
exit /b 0

:ERR
echo [build_luajit] Build FAILED. Check the tail of %LOG% for details.
exit /b 1
