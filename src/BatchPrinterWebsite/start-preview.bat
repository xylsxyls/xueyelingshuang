@echo off
chcp 65001 >nul
cd /d "%~dp0"
python build.py
if errorlevel 1 goto error
python verify.py
if errorlevel 1 goto error
echo.
echo Open http://127.0.0.1:4173/ in your browser.
echo Press Ctrl+C to stop.
python serve.py
exit /b
:error
echo Build or verification failed. See the error above.
pause
exit /b 1
