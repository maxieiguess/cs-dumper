@echo off
setlocal
cd /d "%~dp0"
cmake -S . -B build -A x64
if errorlevel 1 exit /b %errorlevel%
cmake --build build --config Release --parallel
if errorlevel 1 exit /b %errorlevel%
ctest --test-dir build -C Release --output-on-failure
exit /b %errorlevel%
