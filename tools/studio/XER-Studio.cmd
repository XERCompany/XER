@echo off
setlocal
python -B "%~dp0desktop.py"
if errorlevel 1 pause
