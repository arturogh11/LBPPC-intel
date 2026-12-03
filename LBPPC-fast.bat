@echo off
rem LBPPC launcher with the risky speed tricks on. If lights flicker or glow looks wrong, use LBPPC.bat.
cd /d "%~dp0"
set LBPPC_LIGHT_EVERY=2
call "%~dp0LBPPC.bat"
