@echo off
chcp 65001 >nul
call "D:\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d E:\work\tools\AlgoCopy
if exist build rmdir /s /q build
cmake -S . -B build -G Ninja -DLLVM_ROOT=D:/dev/dev-env/llvm23/clang+llvm-23.1.5-x86_64-pc-windows-msvc -DZLIB_LIB=D:/dev/dev-env/llvm23/dl/zlibsrc/zlib-1.3.1/zlib.lib -DZSTD_LIB=D:/dev/dev-env/llvm23/dl/zstd-1.5.7/out/zstd.lib -DZSTD_INCLUDE=D:/dev/dev-env/llvm23/dl/zstd-1.5.7/lib
echo CFG_EXIT=%ERRORLEVEL%
cmake --build build
echo BUILD_EXIT=%ERRORLEVEL%
