@echo off
setlocal
cd /d "%~dp0"
chcp 65001 >nul

if not exist "build" mkdir "build"

if not exist "build\social_agent.exe" (
    echo [BigFood AI] Dang bien dich ma nguon C11...
    gcc -std=c11 -Wall -Wextra -Werror -pedantic -O2 -Iinclude src/main.c src/collector.c src/sorter.c src/analyzer.c src/reporter.c src/web_server.c -o build/social_agent.exe -lws2_32 -lwinhttp
    if errorlevel 1 (
        echo [LOI] Bien dich that bai! Nhan phim bat ky de thoat.
        pause >nul
        exit /b 1
    )
)

netstat -ano | findstr ":8080 " | findstr "LISTENING" >nul 2>&1
if not errorlevel 1 (
    echo [BigFood AI] Server dang chay san tai http://127.0.0.1:8080 - Dang mo trinh duyet...
    start "" "http://127.0.0.1:8080"
    exit /b 0
)

echo [BigFood AI] Dang khoi dong Server C11 va mo http://127.0.0.1:8080 ...
start "" /b powershell -NoProfile -Command "Start-Sleep -Milliseconds 800; Start-Process 'http://127.0.0.1:8080'"
"build\social_agent.exe"
pause
