@echo off
setlocal
cd /d "%~dp0"
if "%~1"=="" goto run_normal
if /i "%~x1"==".zip" goto run_open
if /i "%~x1"==".7z" goto run_open
if /i "%~x1"==".rar" goto run_open
if /i "%~x1"==".json" goto run_open
if /i "%~x1"==".dll" goto run_open
if exist "%~1\NUL" goto run_open
goto run_normal
:run_open
where py >nul 2>nul
if %errorlevel%==0 goto py_open
where python >nul 2>nul
if %errorlevel%==0 goto python_open
goto missing
:py_open
py -3 main.py --open %*
exit /b %errorlevel%
:python_open
python main.py --open %*
exit /b %errorlevel%
:run_normal
where py >nul 2>nul
if %errorlevel%==0 goto py_normal
where python >nul 2>nul
if %errorlevel%==0 goto python_normal
goto missing
:py_normal
py -3 main.py %*
exit /b %errorlevel%
:python_normal
python main.py %*
exit /b %errorlevel%
:missing
echo Dirt Town Native Mod Loader requires Python 3.10 or later.
echo Download Python from https://www.python.org/downloads/ (include tcl/tk for the GUI).
pause
exit /b 1
