@echo off
REM Builds cufffmt.exe (the source formatter) against the CuffScript engine in ..\engine. Run from anywhere.
REM Requires a MinGW-w64 g++ on PATH; set CXX to use another compiler.

setlocal
cd /d "%~dp0"

if not defined CXX set "CXX=g++"

"%CXX%" -std=c++17 -Wall -Wextra -O2 -DNDEBUG -Wl,--stack,8388608 -s -static ^
    -o cufffmt.exe main.cpp -lshell32

if %ERRORLEVEL% NEQ 0 (
    echo Build failed.
    exit /b 1
)

echo Built formatter\cufffmt.exe
endlocal
