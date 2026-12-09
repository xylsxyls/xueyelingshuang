@echo off
setlocal
cd /d "%~dp0"
python build.py
if errorlevel 1 goto failed
python verify.py
if errorlevel 1 goto failed
python serve.py --open
if errorlevel 1 goto failed
exit /b 0
:failed
echo Build, verification or preview failed. See the error above.
pause
exit /b 1
