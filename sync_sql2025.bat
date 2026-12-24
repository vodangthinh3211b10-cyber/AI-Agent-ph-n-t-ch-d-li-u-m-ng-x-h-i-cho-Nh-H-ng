@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo [BigFood AI] Dang dong bo du lieu CSV len SQL Server 2025 (.\SQLEXPRESS02 - BigFoodDB)...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0database\sync_to_sql2025.ps1"
if errorlevel 1 (
    echo [LOI] Dong bo that bai! Kiem tra service MSSQL$SQLEXPRESS02 dang chay.
) else (
    echo [HOAN TAT] Da dong bo thanh cong len BigFoodDB!
)
pause
