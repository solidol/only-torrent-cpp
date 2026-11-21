@rem +---------------------------------------------------------------------+
@rem | EN  Builds the x64 Release client and stages its runtime files.     |
@rem | UK  Збирає клієнт x64 Release і копіює файли, потрібні для запуску. |
@rem +---------------------------------------------------------------------+
@echo off
setlocal
cd /d "%~dp0"
set "OT_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%I in (`"%OT_VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "OT_VS=%%I"
set "OT_CMAKE=%OT_VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%OT_CMAKE%" (
    echo Visual Studio 2022 with C++ and CMake is required.
    exit /b 1
)
"%OT_CMAKE%" -S . -B build -G "Visual Studio 17 2022" -A x64 || exit /b 1
"%OT_CMAKE%" --build build --config Release || exit /b 1
"%OT_CMAKE%" --install build --config Release || exit /b 1
