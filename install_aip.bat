@echo off
setlocal
rem ===========================================================================
rem  install_aip.bat  -- copy AiSmartGroup.aip into Illustrator's Plug-ins folder
rem                      (兰雅智能群组 · 作者 兰雅 lyvba.com)
rem
rem  double-click it (it will ask for administrator rights by itself)
rem  run with /u to uninstall
rem ===========================================================================

rem 这个文件是 UTF-8 存的，先切到 65001，下面回显的中文才不会乱码
chcp 65001 >nul

set "SRC=%~dp0bin\Release\AiSmartGroup.aip"
set "DST=C:\Program Files\Adobe\Adobe Illustrator 2023\Plug-ins"
set "TARGET=%DST%\AiSmartGroup.aip"

net session >nul 2>&1
if errorlevel 1 (
    echo Requesting administrator rights ...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

if /i "%~1"=="/u" goto uninstall

if not exist "%SRC%" goto nosrc
if not exist "%DST%" (
    echo [X] Plug-ins folder not found:
    echo     %DST%
    pause
    exit /b 1
)

rem --- Illustrator 开着的时候 DLL 被占用，复制必然失败（昨天多半就是卡在这）---
tasklist /fi "imagename eq Illustrator.exe" 2>nul | findstr /i "Illustrator.exe" >nul
if not errorlevel 1 (
    echo.
    echo [!] Illustrator is running. Close it first, otherwise the file is locked
    echo     and the copy will silently fail.
    echo.
    choice /c YN /m "Close Illustrator now automatically"
    if errorlevel 2 goto closefirst
    taskkill /im Illustrator.exe >nul 2>&1
    ping -n 3 127.0.0.1 >nul
)

copy /y "%SRC%" "%TARGET%" >nul
if errorlevel 1 goto fail
if not exist "%TARGET%" goto fail

echo.
echo  Installed: %TARGET%
for %%F in ("%TARGET%") do echo  Size     : %%~zF bytes
echo.
echo  Restart Illustrator, then the menu is at:
echo     Window ^> Utilities ^> 兰雅智能群组     ^(窗口 ^> 实用程序 ^> 兰雅智能群组^)

echo.

echo   First item inside is ^"群组面板^" ^(the floating panel^); the rest are dialog commands.
echo.
echo  作者 兰雅 · lyvba.com
echo.
echo  If nothing works, every run appends to %%TEMP%%\AiSmartGroup.log
echo  (open it from the panel flyout menu) and send that log back.
echo.
pause
exit /b 0

:closefirst
echo  Please close Illustrator and run this again.
pause
exit /b 1

:uninstall
if exist "%TARGET%" del /q "%TARGET%"
if exist "%TARGET%" (
    echo [X] remove failed - close Illustrator first
    pause
    exit /b 1
)
echo  Removed AiSmartGroup.aip from Plug-ins
pause
exit /b 0

:nosrc
echo [X] not found: %SRC%
echo     run build_cl.bat "D:\AI2023SDK" first
pause
exit /b 1

:fail
echo [X] copy failed.
echo     Most likely Illustrator is still running, or you are not elevated.
echo     Target: %TARGET%
pause
exit /b 1
