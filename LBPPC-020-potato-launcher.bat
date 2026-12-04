@echo off
rem Potato launcher: no shadows, bloom, lights or tutorial videos. Lights-on version: LBPPC-020-potato-launcher-LIGHTS-ON-backup.bat
cd /d "%~dp0"
set LBPPC_NO_SHADOWS=1
set LBPPC_SKIP_PS=f866d99c,ceaef404,2e4c3c9c,ee65c131,905c939e
set LBPPC_NO_TUTORIAL_VIDEOS=1
set LBPPC_60FPS=0
call "%~dp0LBPPC.bat"
