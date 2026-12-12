@echo off
REM TreeTalk Guardian - double-click to preview the dashboard with demo trees (Windows)
cd /d "%~dp0backend"
where node >nul 2>nul
if errorlevel 1 (
  echo Node.js is not installed. Download it from https://nodejs.org , install it, then double-click this file again.
  pause
  exit /b
)
if not exist node_modules call npm install
set DEMO=1
set API_KEY=demo-key
start "" cmd /c "timeout /t 5 /nobreak >nul && start http://localhost:3000"
echo.
echo Dashboard running at http://localhost:3000  (close this window to stop it)
echo.
npm start
pause
