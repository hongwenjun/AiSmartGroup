@echo off
setlocal
rem ===========================================================================
rem  build_cl.bat  -- build AiSmartGroup.aip with cl.exe only (no Visual Studio)
rem
rem  usage:  build_cl.bat "D:\AI2023SDK"
rem  env:    MSVC=<dir containing bin\cl.exe>   default: C:\MSVC2022
rem ===========================================================================

cd /d "%~dp0"

set "SDK=%~1"
if "%SDK%"=="" set "SDK=%AISDK%"
if "%SDK%"=="" set "SDK=D:\AI2023SDK"
set "SDK=%SDK:"=%"

set "MSVCDIR=%MSVC%"
if "%MSVCDIR%"=="" set "MSVCDIR=C:\MSVC2022"

echo.
echo [1/4] SDK    : %SDK%
if not exist "%SDK%\samplecode\common\includes\IllustratorSDK.h" goto no_sdk
echo [2/4] cl.exe : %MSVCDIR%\bin\cl.exe
if not exist "%MSVCDIR%\bin\cl.exe" goto no_cl

set "PATH=%MSVCDIR%\bin;%PATH%"
set "INCLUDE=%MSVCDIR%\include"
set "LIB=%MSVCDIR%\lib"

set INC=/I"%SDK%\illustratorapi\illustrator" /I"%SDK%\illustratorapi\pica_sp" /I"%SDK%\illustratorapi\ate" /I"%SDK%\samplecode\common\includes" /Isrc /Ires
set DEFS=/DWIN_ENV=1 /DWIN32 /D_WINDOWS /D_USRDLL /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /D_SILENCE_CXX17_ITERATOR_BASE_CLASS_DEPRECATION_WARNING
set WARN=/W3 /wd4828

if not exist "bin\Release" mkdir "bin\Release"
if not exist "build\obj" mkdir "build\obj"

echo [3/4] compile
cl.exe /nologo /c /EHsc /MD /O2 /std:c++17 /utf-8 %WARN% %DEFS% %INC% ^
  src\Plugin.cpp src\Suites.cpp src\SmartGroup.cpp src\OptionsDialog.cpp src\Algo.cpp ^
  src\Panel.cpp src\PanelUI.cpp ^
  "%SDK%\illustratorapi\illustrator\IAIUnicodeString.cpp" ^
  /Fobuild\obj\ /Fdbuild\obj\vc.pdb
if errorlevel 1 goto fail

echo       resources
rc.exe /nologo /I"res" /fo"build\obj\SmartGroup.res" "res\SmartGroup.rc"
if errorlevel 1 goto fail

echo [4/4] link
link.exe /nologo /DLL /MACHINE:X64 /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF ^
  /EXPORT:PluginMain ^
  /OUT:"bin\Release\AiSmartGroup.aip" ^
  build\obj\Plugin.obj build\obj\Suites.obj build\obj\SmartGroup.obj ^
  build\obj\OptionsDialog.obj build\obj\Algo.obj ^
  build\obj\Panel.obj build\obj\PanelUI.obj ^
  build\obj\IAIUnicodeString.obj ^
  build\obj\SmartGroup.res build\PiPL.res ^
  user32.lib advapi32.lib gdi32.lib comctl32.lib ole32.lib shell32.lib
if errorlevel 1 goto fail

echo       check PiPL
python tools\pe_pipl_dump.py "bin\Release\AiSmartGroup.aip" 2>nul | findstr /i PIPL >nul
if errorlevel 1 (echo       [W] no PIPL resource - Illustrator will ignore this plugin) else (echo       PIPL OK)

echo.
echo ===== OK: %~dp0bin\Release\AiSmartGroup.aip =====
exit /b 0

:no_sdk
echo    [X] missing %SDK%\samplecode\common\includes\IllustratorSDK.h
exit /b 1

:no_cl
echo    [X] missing %MSVCDIR%\bin\cl.exe
exit /b 1

:fail
echo    [X] build failed, see errors above
exit /b 1
