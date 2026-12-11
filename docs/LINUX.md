# 在 Linux（Debian 13 等）上使用 AlgoCopy

## 为什么在 Linux 上会报 `spawn .../bin/algocopy.exe EACCES`

Marketplace 上发布的 VSIX 目前内嵌的是 **Windows 版 CLI**：`bin/algocopy.exe`（一个 Windows PE 程序）。在 Linux/macOS 上它无法执行，插件解析到它去 `spawn` 时就会失败（`EACCES` / `ENOEXEC`）。

解决方式：在 Linux 上**本地构建一份原生 CLI**，然后让插件用它。插件已做以下改进：在 POSIX 上不再回退到 `.exe`，spawn 前自动补可执行位（`chmod +x`），并在缺原生 CLI 时给出明确提示。

## 一、构建原生 CLI

Debian 13 / Ubuntu 先装依赖：

```bash
sudo apt install -y cmake ninja-build g++ zlib1g-dev libzstd-dev curl xz-utils
```

在仓库根目录执行（脚本会自动下载官方 LLVM 23.1.5 Linux 预编译包，或复用指定的 `LLVM_ROOT`）：

```bash
bash scripts/build-linux.sh
# 或：bash scripts/build-linux.sh /opt/llvm-23.1.5
```

产物：`build-linux/algocopy`（同目录会自动带 `clang-resource/`）。

## 二、让 VS Code 插件用上它

任选其一：

1. 在 `.vscode/settings.json` 或用户设置里指定：

   ```json
   { "algocopy.executablePath": "/绝对路径/AlgoCopy/build-linux/algocopy" }
   ```

2. 或把 CLI 构建到**你的工作区**的 `build/algocopy`（插件查找顺序里有“工作区 `build/`”这一项，会自动发现）。

> 插件查找顺序：`algocopy.executablePath` → 环境变量 `ALGOCOPY_EXE` → 扩展内嵌 `bin/` → 工作区 `build/` → `PATH`。

## 三、顺手检查 includePaths（常见坑）

如果是从 Windows 同步过来的设置，`algocopy.includePaths` 里可能是 Windows 盘符路径（例如 `E:/work/cpp/include`）。在 Linux 上要改成对应路径：

```json
{ "algocopy.includePaths": ["/home/<你>/work/cpp/include"] }
```

参数里出现 `-IE:/work/cpp/include` 就是这个问题。

## 四、可选：直接在 Linux 上用 CLI

```bash
./build-linux/algocopy main.cpp -I include --std=c++20 --verify-isolated -o submit.cpp
```

`algocopy` 与 `clang-resource/` 必须放在同一目录（脚本构建时已自动复制）。
