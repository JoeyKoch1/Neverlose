@echo off
rem ============================================================
rem  build sig_check (x64)
rem ============================================================
setlocal

set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo [!] vcvars64.bat not found - edit VCVARS in this script
    exit /b 1
)

call "%VCVARS%" >nul

cl /nologo /std:c++20 /O2 /EHsc /W3 /MT ^
   /D_CRT_SECURE_NO_WARNINGS ^
   main.cpp ^
   /Fe:sig_check.exe ^
   /link advapi32.lib

if errorlevel 1 (
    echo [!] build failed
    exit /b 1
)

del /q *.obj 2>nul
echo [+] built sig_check.exe