@echo off
rem 0.2.0 + Intel fixes, on test saves, 960x540, 30 fps
C:\msys64\usr\bin\env.exe MSYSTEM=CLANG64 C:\msys64\usr\bin\bash.exe -lc "bash /c/Users/arturogh11/src/run020.sh 960x540 3600 play020 LBPPC_PRESENT=dxgi"
pause
