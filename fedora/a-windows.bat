@echo off
REM SSBU-Recomp — build en Windows (llevar esta carpeta SSBU-Recomp a un PC Windows)
REM Requiere: Python 3.10+, LLVM 9.0.0, MSVC Build Tools + Windows SDK,
REM SDL3-VC, Vulkan-Headers, glslang Windows, checkout suyu. Ver recomp-os\BUILDING.md
setlocal
cd /d %~dp0
where python >nul 2>&1 || (echo Falta Python & exit /b 1)
if not exist dump\exefs\main (echo Falta dump\exefs\main ^(dump 13.0.2 o 13.0.4^) & exit /b 1)
if not exist dump\romfs\data.arc (echo Falta dump\romfs\data.arc & exit /b 1)
mkdir userdata 2>nul
python recomp-os\scripts\setup.py --dump dump --jobs 20 %*
if errorlevel 1 (echo BUILD FALLO: revisa build\logs & exit /b 1)
echo BUILD OK. Jugar con: python recomp-os\scripts\run.py --userdata userdata
