@echo off
REM Baut ixxat_j2534.dll (32 Bit) und das Testprogramm tests\j2534_cli.exe mit TinyCC 0.9.27.
REM TinyCC wird in src\tcc\ erwartet; ein anderer Ort geht mit:  set TCC=C:\Pfad\zu\tcc.exe
setlocal
cd /d "%~dp0"
if "%TCC%"=="" set TCC=tcc\tcc.exe
if not exist "%TCC%" echo TinyCC fehlt: %TCC% & exit /b 1
"%TCC%" -Wall -shared ixxat_j2534.c -o ..\ixxat_j2534.dll || exit /b 1
if exist ..\ixxat_j2534.def del ..\ixxat_j2534.def
py -I undecorate_exports.py ..\ixxat_j2534.dll || exit /b 1
"%TCC%" -Wall ..\tests\j2534_cli.c -o ..\tests\j2534_cli.exe || exit /b 1
echo OK
