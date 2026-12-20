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

echo Building SpotiLite.exe (C++20 Native Win32)...
windres src/app.rc -O coff -o src/app_res.o
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Resource compilation failed.
    exit /b 1
)

g++ -std=c++20 -O2 -s -Wall -Wextra -mwindows -municode ^
    -I src ^
    src/main.cpp ^
    src/main_window.cpp ^
    src/settings_dialog.cpp ^
    src/soloist_manager.cpp ^
    src/spotify_api.cpp ^
    src/http_client.cpp ^
    src/ws_client.cpp ^
    src/config.cpp ^
    src/app_res.o ^
    -lgdiplus -lgdi32 -luser32 -lcomctl32 -lcomdlg32 -lshell32 -ldwmapi -lwinhttp -lws2_32 -lcrypt32 -lbcrypt -lpsapi -lshlwapi -lole32 ^
    -o SpotiLite.exe

set "BUILD_ERR=%ERRORLEVEL%"
if exist src\app_res.o del /q src\app_res.o
if %BUILD_ERR% NEQ 0 (
    echo [ERROR] Build failed.
    exit /b 1
)
echo [OK] SpotiLite.exe built successfully.
exit /b 0

:add_path
if exist "%~1\g++.exe" set "PATH=%~1;%PATH%"
exit /b 0
