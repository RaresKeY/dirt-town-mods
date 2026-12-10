@echo off
setlocal
cd /d "%~dp0"
set "OPEN_DROP="
if not "%~1"=="" (
    if /i "%~x1"==".zip" set "OPEN_DROP=1"
    if /i "%~x1"==".json" set "OPEN_DROP=1"
)
where py >nul 2>nul
if %errorlevel%==0 (
    if defined OPEN_DROP (
        py -3 main.py --open %*
    ) else (
        py -3 main.py %*
    )
    exit /b %errorlevel%
)
where python >nul 2>nul
if %errorlevel%==0 (
    if defined OPEN_DROP (
        python main.py --open %*
    ) else (
        python main.py %*
    )
    exit /b %errorlevel%
)
echo Dirt Town Native Mod Loader requires Python 3.10 or later.
echo Download Python from https://www.python.org/downloads/ (include tcl/tk for the GUI).
pause
exit /b 1
