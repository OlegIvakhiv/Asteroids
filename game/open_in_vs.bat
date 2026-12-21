@echo off
rem Generates the Visual Studio solution and opens it.
rem First run: vcpkg downloads and builds the libraries (10-20 min), later runs take seconds.
cd /d "%~dp0"
cmake --preset windows
if errorlevel 1 (
    echo.
    echo CMake failed - see the messages above.
    pause
    exit /b 1
)
start "" "out\build\windows\ModularSpaceEngine.sln"
