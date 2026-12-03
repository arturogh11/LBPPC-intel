@echo off
rem LBPPC launcher with the moving-light effects off (biggest speed gain, darker and flatter lighting).
rem Too dark or something looks broken: use LBPPC-fast.bat or LBPPC.bat.
cd /d "%~dp0"
set LBPPC_SKIP_PS=2e4c3c9c,ee65c131,905c939e
call "%~dp0LBPPC.bat"
