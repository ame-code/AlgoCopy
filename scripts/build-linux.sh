#!/usr/bin/env bash
# 在 Linux（Debian 13 / Ubuntu 等）上从源码构建 AlgoCopy CLI。
# 产物：build-linux/algocopy（旁边自动带 clang-resource/）。
#
# 依赖：cmake、ninja、g++、zlib1g-dev、libzstd-dev，以及官方 LLVM 23.1.5 Linux 预编译包。
#   Debian/Ubuntu 先装基础依赖：
#     sudo apt install -y cmake ninja-build g++ zlib1g-dev libzstd-dev curl xz-utils
# 用法：
#   bash scripts/build-linux.sh              # 自动下载/复用 LLVM 到 ~/.local/llvm-23.1.5-linux
#   bash scripts/build-linux.sh /opt/llvm    # 或指定已解压的 LLVM_ROOT
#   LLVM_ROOT=/opt/llvm bash scripts/build-linux.sh
set -euo pipefail

LLVM_VERSION=23.1.5
LLVM_ASSET="LLVM-${LLVM_VERSION}-Linux-X64.tar.xz"
LLVM_URL="https://github.com/llvm/llvm-project/releases/download/llvmorg-${LLVM_VERSION}/${LLVM_ASSET}"

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

LLVM_ROOT="${1:-${LLVM_ROOT:-$HOME/.local/llvm-${LLVM_VERSION}-linux}}"

need() {
  command -v "$1" >/dev/null 2>&1 || {
    echo "缺少依赖：$1。Debian/Ubuntu 可执行：sudo apt install -y cmake ninja-build g++ zlib1g-dev libzstd-dev curl xz-utils" >&2
    exit 1
  }
}
need cmake; need ninja; need g++; need curl; need xz

find_lib() {
  local n="$1" p
  p="$(gcc -print-file-name="$n")"
  if [ "$p" != "$n" ] && [ -e "$p" ]; then echo "$p"; return; fi
  for d in /usr/lib/x86_64-linux-gnu /usr/lib64 /usr/lib /usr/local/lib; do
    [ -e "$d/$n" ] && { echo "$d/$n"; return; }
  done
}

if [ ! -d "$LLVM_ROOT/lib/cmake/llvm" ]; then
  echo "未找到 LLVM ${LLVM_VERSION}（$LLVM_ROOT），开始下载：$LLVM_URL"
  mkdir -p "$(dirname "$LLVM_ROOT")"
  tmp="$(mktemp -d)"
  curl -L --retry 3 -o "$tmp/$LLVM_ASSET" "$LLVM_URL"
  mkdir -p "$tmp/extract"
  tar -xf "$tmp/$LLVM_ASSET" -C "$tmp/extract"
  src="$(find "$tmp/extract" -maxdepth 1 -mindepth 1 -type d | head -n1)"
  rm -rf "$LLVM_ROOT"
  mv "$src" "$LLVM_ROOT"
  rm -rf "$tmp"
fi

ZLIB_LIB="$(find_lib libz.so)"
ZSTD_LIB="$(find_lib libzstd.so)"
if [ -z "$ZLIB_LIB" ] || [ -z "$ZSTD_LIB" ]; then
  echo "未找到 zlib/zstd 的 .so，请安装：sudo apt install -y zlib1g-dev libzstd-dev" >&2
  exit 1
fi

cmake -S "$root" -B "$root/build-linux" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DLLVM_ROOT="$LLVM_ROOT" \
  -DZLIB_LIB="$ZLIB_LIB" \
  -DZSTD_LIB="$ZSTD_LIB" \
  -DZSTD_INCLUDE="/usr/include"
cmake --build "$root/build-linux"

echo
echo "构建完成：$root/build-linux/algocopy"
"$root/build-linux/algocopy" --version || true
echo
echo "在 VS Code 设置里二选一，让插件用上这个原生 CLI："
echo "  1) 指定路径：\"algocopy.executablePath\": \"$root/build-linux/algocopy\""
echo "  2) 或在你的工作区里构建到 build/algocopy（插件会自动发现 workspace/build/algocopy）"
