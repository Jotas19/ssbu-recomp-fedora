@echo off
rem Actualiza SSBU-Recomp desde GitHub (github.com/Jotas19/ssbu-recomp-fedora, rama fedora-1302) y recompila SOLO lo que
rem cambio, con lo que elegiste al instalar (scripts\install.py: update.py + setup.py reanudable). Tus saves, build\,
rem deps\ y config\ no se tocan. No hace falta volver a descargar el codigo.
cd /d "%~dp0"
set "PY="
if exist deps\python\python.exe set "PY=%~dp0deps\python\python.exe"
if not defined PY if exist build\python_path.txt set /p PY=<build\python_path.txt
if defined PY if not exist "%PY%" set "PY="
if not defined PY (
    echo Primero instala el juego con "Install SSBU.bat".
    pause
    exit /b 1
)
rem Todo lo que sigue va en UN bloque: cmd lo lee entero antes de ejecutarlo, asi que no importa que la actualizacion
rem reescriba este mismo archivo mientras corre.
(
    echo === Actualizando SSBU-Recomp desde GitHub ===
    "%PY%" scripts\install.py --no-gui
    if errorlevel 1 (
        echo.
        echo La actualizacion no termino: lee el texto de arriba. Puedes ejecutar "Update SSBU.bat" otra vez: sigue donde quedo.
        pause
        exit /b 1
    )
    echo.
    echo Listo: SSBU-Recomp esta actualizado.
    if /i not "%~1"=="--from-play" pause
    exit /b 0
)
