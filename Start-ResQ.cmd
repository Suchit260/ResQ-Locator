@echo off
setlocal
cd /d "%~dp0"
gcc -std=c11 -Wall -Wextra -Wpedantic resq_web.c -o resq_web.exe -lws2_32 -lm
if errorlevel 1 (
  echo Build failed. Install MinGW GCC and ensure gcc is on PATH.
  pause
  exit /b 1
)
echo Open http://127.0.0.1:8080 in your browser.
echo Keep this window open while using ResQ. Press Ctrl+C to stop.
resq_web.exe
pause
