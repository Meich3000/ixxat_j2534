@echo off
REM Baut out\j2534-for-simplycan.dll (32 Bit, TinyCC 0.9.27) und out\j2534-for-simplycan_Setup_VERSION.exe (C#-Compiler von Windows).
REM TinyCC wird in src\tcc\ erwartet; ein anderer Ort geht mit:  set TCC=C:\Pfad\zu\tcc.exe
REM "build.bat test" baut zusaetzlich die Testprogramme.
setlocal
cd /d "%~dp0"
set VER=1.1.1
if "%TCC%"=="" set TCC=tcc\tcc.exe
set CSC=%SystemRoot%\Microsoft.NET\Framework\v4.0.30319\csc.exe
if not exist "%TCC%" echo TinyCC fehlt: %TCC% & exit /b 1
if not exist "%CSC%" echo C#-Compiler fehlt: %CSC% & exit /b 1
if not exist ..\out md ..\out

"%TCC%" -Wall -shared j2534-for-simplycan.c -o ..\out\j2534-for-simplycan.dll || exit /b 1
if exist ..\out\j2534-for-simplycan.def del ..\out\j2534-for-simplycan.def
py -I undecorate_exports.py ..\out\j2534-for-simplycan.dll || exit /b 1

set CS="%CSC%" /nologo /warn:4 /optimize /codepage:65001 /target:winexe /platform:x86 /resource:..\out\j2534-for-simplycan.dll,dll
%CS% /win32manifest:setup.manifest /out:..\out\j2534-for-simplycan_Setup_%VER%.exe setup.cs || exit /b 1

if /i not "%1"=="test" goto fertig
"%TCC%" -Wall ..\tests\j2534_cli.c -o ..\out\j2534_cli.exe || exit /b 1
%CS% /define:TEST /out:..\out\setup_test.exe setup.cs || exit /b 1
:fertig
echo OK
