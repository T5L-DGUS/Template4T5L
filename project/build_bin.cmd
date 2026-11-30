@echo off
setlocal
set "T5L_OUTPUT=%~dp0Objects"
if not exist "%T5L_OUTPUT%\srec_cat.exe" (
    echo ERROR: Missing "%T5L_OUTPUT%\srec_cat.exe". BIN was not updated.
    exit /b 1
)
if not exist "%T5L_OUTPUT%\T5L51.hex" (
    echo ERROR: Missing "%T5L_OUTPUT%\T5L51.hex". BIN was not updated.
    exit /b 1
)
"%T5L_OUTPUT%\srec_cat.exe" "%T5L_OUTPUT%\T5L51.hex" -Intel -o "%T5L_OUTPUT%\T5L51.bin" -Binary
if errorlevel 1 exit /b 1
echo Updated "%T5L_OUTPUT%\T5L51.bin".
exit /b 0
