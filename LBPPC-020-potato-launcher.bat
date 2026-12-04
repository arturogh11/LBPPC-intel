@echo off
rem Launcher in potato mode: no shadows, no bloom, lights ON (lights off freezes). Copy of the test saves in user\savedata.
cd /d "%~dp0"
set LBPPC_NO_SHADOWS=1
set LBPPC_SKIP_PS=f866d99c,ceaef404
set LBPPC_60FPS=0
call "%~dp0LBPPC.bat"
