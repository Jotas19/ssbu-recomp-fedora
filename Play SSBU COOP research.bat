@echo off
rem Same as "Play SSBU.bat", with the Classic co-op research turned on (plan\COOP_CLASSIC_ONLINE.md, phase C0).
rem It only writes "coop research:" lines to the log (build\logs\game_*.log); it changes nothing in the game.
cd /d "%~dp0"
set "PY="
if exist deps\python\python.exe set "PY=%~dp0deps\python\python.exe"
if not defined PY if exist build\python_path.txt set /p PY=<build\python_path.txt
if defined PY if not exist "%PY%" set "PY="
if not defined PY set "PY=python"
"%PY%" scripts\run.py --play --seconds 0 --env SSBU_COOP_RESEARCH=1
if errorlevel 1 pause
