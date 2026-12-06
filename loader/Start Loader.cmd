@echo off
setlocal
cd /d "%~dp0"
where py >nul 2>nul
if %errorlevel%==0 (
    py -3 main.py %*
    exit /b %errorlevel%
)
where python >nul 2>nul
if %errorlevel%==0 (
    python main.py %*
    exit /b %errorlevel%
)
echo Dirt Town Native Mod Loader requires Python 3.10 or later.
echo Download Python from https://www.python.org/downloads/ (include tcl/tk for the GUI).
pause
exit /b 1
