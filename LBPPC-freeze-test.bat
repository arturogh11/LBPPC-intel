@echo off
rem Freeze test: LBPPC-max-speed.bat, but frames are shown through DXGI instead of Vulkan.
cd /d "%~dp0"
set LBPPC_PRESENT=dxgi
call "%~dp0LBPPC-max-speed.bat"
