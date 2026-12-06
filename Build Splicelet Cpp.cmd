@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build.ps1" %*
set "SpliceletBuildExit=%errorlevel%"
if "%SpliceletBuildExit%"=="0" echo Build complete. Open Launch Splicelet Cpp.cmd to start the updated build.
pause
exit /b %SpliceletBuildExit%
