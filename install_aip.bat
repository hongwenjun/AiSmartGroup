@echo off
setlocal
rem ===========================================================================
rem  install_aip.bat  -- copy AiSmartGroup.aip into Illustrator's Plug-ins folder
rem
rem  double-click it (it will ask for administrator rights by itself)
rem  run with /u to uninstall
rem ===========================================================================

set "SRC=%~dp0bin\Release\AiSmartGroup.aip"
set "DST=C:\Program Files\Adobe\Adobe Illustrator 2023\Plug-ins"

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

copy /y "%SRC%" "%DST%\AiSmartGroup.aip" >nul
if errorlevel 1 goto fail

echo.
echo  Installed: %DST%\AiSmartGroup.aip
echo.
echo  Restart Illustrator and look for:
echo     Window ^> Utilities ^> AI Smart Group
echo  ^(if that group name is missing in your language pack, the plugin
echo   falls back to its own top-level menu group^)
echo.
pause
exit /b 0

:uninstall
if exist "%DST%\AiSmartGroup.aip" del /q "%DST%\AiSmartGroup.aip"
echo  Removed AiSmartGroup.aip from Plug-ins
pause
exit /b 0

:nosrc
echo [X] not found: %SRC%
echo     run build_cl.bat "D:\AI2023SDK" first
pause
exit /b 1

:fail
echo [X] copy failed
pause
exit /b 1
