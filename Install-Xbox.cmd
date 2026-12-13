@echo off
setlocal
cd /d "%~dp0" || exit /b 1
set "PYTHONDONTWRITEBYTECODE=1"
python.exe -I -B src\xbox\tools\install_xbox.py %*
exit /b %errorlevel%
