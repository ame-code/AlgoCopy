@echo off
call "D:\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d E:\work\tools\AlgoCopy
cl /nologo /c /std:c++20 /Zc:preprocessor /EHsc /I"D:\llvm23\clang+llvm-23.1.5-x86_64-pc-windows-msvc\include" spike\d.cpp /Fo:spike\d.obj