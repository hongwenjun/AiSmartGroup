@echo off
chcp 65001 >nul
setlocal enabledelayedexpansion
rem ===========================================================================
rem  build_aip.bat  -- 一条命令把 AiSmartGroup 编成 .aip
rem
rem  用法：
rem     build_aip.bat "D:\Adobe Illustrator 2023 SDK"
rem  或者先设环境变量 AISDK，再直接双击本文件。
rem ===========================================================================

set "SDK=%~1"
if "%SDK%"=="" set "SDK=%AISDK%"
if "%SDK%"=="" set "SDK=C:\Program Files\Adobe\Adobe Illustrator 2023 SDK"
set "SDK=%SDK:"=%"

echo.
echo [1/4] 检查 Illustrator SDK
echo        %SDK%
if not exist "%SDK%\source\IllustratorSDK.h" goto no_sdk

echo.
echo [2/4] 查找 MSBuild
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vs
set "MSBUILD="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSBUILD=%%i"
if not defined MSBUILD goto no_vs
echo        %MSBUILD%

echo.
echo [3/4] 生成 PiPL 资源
if exist "%~dp0build\PiPL.res" goto pipl_ok
python "%~dp0tools\make_pipl.py" --name "AI Smart Group" --entry PluginMain --out "%~dp0build\PiPL.res"
if errorlevel 1 goto no_python
goto pipl_done
:pipl_ok
echo        build\PiPL.res 已存在，跳过
:pipl_done

echo.
echo [4/4] 编译 Release ^| x64
"%MSBUILD%" "%~dp0AiSmartGroup.sln" /p:Configuration=Release /p:Platform=x64 /p:AISDK="%SDK%" /v:minimal /nologo
if errorlevel 1 goto build_fail

set "AIP=%~dp0bin\Release\AiSmartGroup.aip"
if not exist "%AIP%" goto build_fail

echo.
echo ===========================================================================
echo  编译成功：%AIP%
echo.
echo  安装（需要管理员权限，把文件复制到 Plug-ins 目录）：
echo    C:\Program Files\Adobe\Adobe Illustrator 2023\Plug-ins\
echo  然后重启 Illustrator，菜单在：窗口 -^> 实用程序 -^> 智能群组
echo ===========================================================================
echo.
pause
exit /b 0

:no_sdk
echo.
echo   [X] 这里没有 source\IllustratorSDK.h
echo.
echo   Illustrator SDK 是免费的，下载步骤：
echo     1. 打开 https://developer.adobe.com/console 并用 Adobe 账号登录
echo     2. 搜索 "Illustrator SDK download" 进入 Adobe 开发者下载页
echo     3. 解压后把解压目录作为参数传进来：
echo          build_aip.bat "D:\AI2023SDK"
echo.
echo   不想装 SDK 的话，直接用 script\SmartGroup.jsx，功能一样。
echo.
pause
exit /b 1

:no_vs
echo   [X] 没找到 MSBuild.exe，本机可能没装 Visual Studio 2022
echo       安装时勾选“使用 C++ 的桌面开发”工作负载即可。
pause
exit /b 1

:no_python
echo   [X] 生成 PiPL.res 失败，请确认已安装 python 并加入 PATH
echo       也可以手动执行 tools\make_pipl.py
pause
exit /b 1

:build_fail
echo.
echo   [X] 编译失败，看上面 MSBuild 的输出
echo       常见原因：AISDK 路径不对 / 没装 C++ 工作负载 / SDK 版本与 AI 版本不匹配
pause
exit /b 1
