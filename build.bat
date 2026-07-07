@echo off
REM ===================================================
REM 嵌赛项目编译脚本
REM 使用方法：在 ESP-IDF 5.3 PowerShell 中运行此脚本
REM 快捷方式：右键 → "Run with PowerShell" 或
REM          在ESP-IDF 5.3 PowerShell终端中输入:
REM          cd C:\Users\Tang\Desktop\Intelligence_QianSai
REM          build.bat (或直接用 idf.py build)
REM ===================================================
cd /d C:\Users\Tang\Desktop\Intelligence_QianSai
idf.py build
if %ERRORLEVEL% EQU 0 (
    echo.
    echo ===================================================
    echo BUILD SUCCESS! Ready to flash:
    echo   idf.py -p COM7 flash monitor
    echo ===================================================
) else (
    echo.
    echo ===================================================
    echo BUILD FAILED! Check errors above.
    echo ===================================================
)
pause
