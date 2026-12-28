@echo off
rem Windows build with MinGW-w64 (g++ on PATH, e.g. from MSYS2). Output goes to tex\
cd /d "%~dp0"
if not exist tex mkdir tex
g++ -O2 -s -std=c++17 -shared -DFD_MODULE src\tikzpp.cpp -o tex\tikzpp_core.dll -static -lpsapi || exit /b 1
g++ -O2 -s -std=c++17 -DFD_CLI src\tikzpp.cpp -o tex\tikzpp.exe -static || exit /b 1
rem Visual Studio instead (x64 Native Tools prompt):
rem   cl /O2 /EHsc /std:c++17 /LD /DFD_MODULE src\tikzpp.cpp /Fe:tex\tikzpp_core.dll psapi.lib
rem   cl /O2 /EHsc /std:c++17 /DFD_CLI src\tikzpp.cpp /Fe:tex\tikzpp.exe
