@echo off
rem LBPPC speed test: GPU profile in the log, shader dumps, and live switches from user\live.txt
rem (edit and save it while the game runs; read every 300 ms).
cd /d "%~dp0"
set BB_GPU_PROFILE=1
set BB_DUMP_SHADERS=1
rem Risky: every GCN legacy multiply as a plain one (remove rem to try).
rem set LBPPC_FAST_LEGACY_MUL=1
set LBPPC_LIVE_FILE=%~dp0user\live.txt
call "%~dp0LBPPC.bat"
