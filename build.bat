@echo off
setlocal
cd /d "%~dp0"

where g++ >nul 2>&1
if %ERRORLEVEL% NEQ 0 call :add_path "%USERPROFILE%\w64devkit\bin"
where g++ >nul 2>&1
if %ERRORLEVEL% NEQ 0 call :add_path "C:\w64devkit\bin"
where g++ >nul 2>&1
if %ERRORLEVEL% NEQ 0 call :add_path "C:\msys64\ucrt64\bin"
where g++ >nul 2>&1
if %ERRORLEVEL% NEQ 0 call :add_path "C:\msys64\mingw64\bin"

where g++ >nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] g++ not found. Install w64devkit or MinGW-w64 and add it to PATH.
    exit /b 1
)

if not exist build mkdir build
where mingw32-make >nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Install mingw32-make or use w64devkit.
    exit /b 1
)
for %%T in (test bench examples) do if /i "%~1"=="%%T" (
    mingw32-make -j4 %%T
    if errorlevel 1 exit /b 1
    exit /b 0
)
mingw32-make -j4 all
if errorlevel 1 exit /b 1
if /i "%~1"=="build-only" exit /b 0
copy /y "build\SpotiLite.exe" "SpotiLite.exe" >nul
if errorlevel 1 (
    echo [INFO] Built build\SpotiLite.exe. Close the running player and run build.bat to install.
    exit /b 1
)
echo [OK] SpotiLite.exe built successfully.
exit /b 0

:add_path
if exist "%~1\g++.exe" set "PATH=%~1;%PATH%"
exit /b 0
