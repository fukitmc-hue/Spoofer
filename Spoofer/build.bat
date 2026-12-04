@echo off
setlocal
where cl >nul 2>&1
if errorlevel 1 (
    echo [!] MSVC not on PATH. Open "x64 Native Tools Command Prompt for VS"
    echo     and run this script from there, or install Build Tools:
    echo     https://aka.ms/vs/17/release/vs_BuildTools.exe
    pause & exit /b 1
)
cl /nologo /std:c++17 /EHsc /O2 /MT /DUNICODE /D_UNICODE /W3 spoofer.cpp ^
   /link /MANIFESTUAC:"level='requireAdministrator' uiAccess='false'" ^
   /SUBSYSTEM:CONSOLE /OUT:VeniceHWIDSpoofer.exe
if errorlevel 1 ( echo [!] build failed & pause & exit /b 1 )
del /q *.obj 2>nul
echo.
echo [+] VeniceHWIDSpoofer.exe built.
pause