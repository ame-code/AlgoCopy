# AlgoCopy

<p align="center"><img src="docs/algocopy-mark.svg" alt="AlgoCopy Logo" width="160" height="160"></p>

> 将依赖本地头文件的多文件 C++ 题解，展开成可以直接提交到 OJ 的单文件代码。

AlgoCopy 基于 LLVM/Clang LibTooling 和 Clang AST 工作，不用正则或简单的文本拼接来猜测 C++ 依赖。它同时提供原生 CLI 和 VS Code 插件。

[![powered by dsh](https://img.shields.io/badge/powered_by-dsh-4D6BFE?style=flat-square&logo=deepseek&logoColor=white)](https://github.com/deepseek-ai/deepseek-harness)

## 目录

- [适合什么场景](#适合什么场景)
- [为什么不用直接拼接 include](#为什么不用直接拼接-include)
- [快速开始](#快速开始)
- [CLI 用法](#cli-用法)
- [VS Code 插件](#vs-code-插件)
- [核心行为](#核心行为)
- [预编译头缓存](#预编译头缓存)
- [测试与打包](#测试与打包)
- [环境变量](#环境变量)
- [已知边界](#已知边界)
- [项目结构与文档](#项目结构与文档)

## 适合什么场景

你可以继续按模块组织竞赛代码：

```text
solution/
├─ main.cpp
└─ include/
   ├─ graph.hpp
   └─ fast_io.hpp
```

提交前用 AlgoCopy 把用户头文件展开到一个文件中：

```bash
algocopy main.cpp -I include --std=c++20 -o submit.cpp --verify-isolated
```

`submit.cpp` 可以直接交给只接受单文件的 OJ。`--verify-isolated` 不会把用户头文件搜索路径传给验证编译器，用来检查输出是否真正自包含。

## 为什么不用直接拼接 `#include`

| 场景 | 直接文本拼接 | AlgoCopy |
| --- | --- | --- |
| 菱形包含或循环包含 | 容易重复定义，甚至无限展开 | 按标准化绝对路径去重；守卫和 `#pragma once` 生效；无界循环会报错 |
| 条件编译 | 可能带入本地调试分支 | 按假定宏集求值，默认只保留 `ONLINE_JUDGE` 分支 |
| 未使用的函数、变量和宏 | 输出体积膨胀 | 从 `main` 和语义根沿 AST 引用关系裁剪 |
| 标准库头 | 可能错误地展开实现细节 | 保留原始 `#include` 行 |
| 错误定位 | 很难追溯到源文件 | 诊断包含文件绝对路径、行号和 include 上下文 |

## 快速开始

### 从已有二进制开始

Windows 发布包包含：

- `algocopy.exe`；
- 与 CLI 配套的 `clang-resource/` 内建头文件；
- 可直接安装的 VS Code VSIX；
- `README.md`、`FEATURES.md`、`docs/`、许可证和第三方归属材料。

CLI 与 `clang-resource/` 必须放在同一目录。运行时还需要一个可用的 `g++`，用于默认目标三元组探测；也可以使用 `--target=` 或 `ALGOCOPY_TARGET` 显式指定。

### 从源码构建

当前主要验证环境是 Windows 11、MSVC、CMake/Ninja、LLVM/Clang 23.1.5 和 MinGW-w64 `g++`。

先准备 LLVM、MSVC 开发者环境和 Node.js，然后在仓库根目录执行：

```powershell
# 准备 zlib/zstd 静态库，一般只需执行一次
pwsh scripts/build-deps.ps1

# 配置项目；LLVM_ROOT 指向解压后的 LLVM/Clang 目录
cmake -S . -B build -G Ninja `
  -DLLVM_ROOT=D:/llvm23/clang+llvm-23.1.5-x86_64-pc-windows-msvc

cmake --build build
```

也可以使用封装脚本：

```bat
scripts\build.bat
```

该脚本会重新创建 `build/`，使用前请确认其中没有需要保留的本地构建产物。构建完成后，CLI 位于 `build/algocopy.exe`，内建头位于 `build/clang-resource/`。

## CLI 用法

```text
algocopy [options] <main.cpp>
algocopy [options] --stdin
```

长选项同时支持 `--name=value` 和 `--name value` 两种写法。

### 输入、输出与搜索路径

| 选项 | 作用 |
| --- | --- |
| `<main.cpp>` | 从主文件读取输入 |
| `--stdin` | 从标准输入读取主文件 |
| `--stdin-name <path>` | 指定 `--stdin` 的虚拟路径，用于相对 `#include` 和诊断 |
| `-o, --output <file>` | 写入指定文件；省略时输出到 stdout |
| `-I, --include <dir>` | 添加头文件搜索路径，可重复；支持 `$HOME`、`${HOME}` 和 `%USERPROFILE%` |

### 解析与条件编译

| 选项 | 作用 |
| --- | --- |
| `-D, --define <name>` | 添加裁剪条件编译使用的宏；默认已有 `ONLINE_JUDGE` |
| `-U, --undef <name>` | 从假定宏集中取消一个宏 |
| `--no-default-defines` | 不自动定义 `ONLINE_JUDGE` |
| `--std=<ver>` | 使用 `c++17`、`c++20`、`c++23` 或 `c++26` 解析；也接受对应的 `gnu++` 写法 |
| `--target=<triple>` | 指定目标三元组；优先级为命令行、`ALGOCOPY_TARGET`、`g++ -dumpmachine` |
| `--keep-conditions` | 保留所有条件分支和声明，只做 include 拼接，不做 AST 裁剪 |

### 校验、诊断与辅助输出

| 选项 | 作用 |
| --- | --- |
| `--verify` | 展开后调用 `g++ -fsyntax-only` 检查；失败时不写输出。会转发相同的 `-std/-I/-D/-U` |
| `--verify-cmd <cmd>` | 指定 `--verify` 使用的编译器；默认是 `g++`，也可由 `ALGOCOPY_VERIFY_CMD` 指定 |
| `--verify-isolated` | 验证时只使用标准、默认 `ONLINE_JUDGE` 和必要的编译参数，不传 `-I`，用于检查输出是否自包含 |
| `--line-directives` | 在片段前插入 `#line`，让展开后的编译错误指回源文件 |
| `--stats-json` | 向 stderr 输出一行 JSON 统计，不污染 stdout |
| `-v, --verbose` | 向 stderr 输出参与展开的文件数、保留/裁掉的声明数和字节数 |
| `--watch` | 监听主文件及参与展开的头文件，变化后重新展开；必须配合 `-o` |
| `--version` | 打印版本 |
| `-h, --help` | 打印帮助 |

### 一个常用的提交前命令

```bash
algocopy main.cpp \
  -I include \
  -D ONLINE_JUDGE \
  --std=c++20 \
  --verify-isolated \
  --line-directives \
  -o submit.cpp
```

如果展开或验证失败，程序返回非零退出码，并在 stderr 给出带路径和行号的诊断；失败时不会留下半成品输出。例如：

```text
D:/work/a.cpp:1:10: error: 'nope.h' file not found
D:/work/a.h:2:10: error: include cycle detected (unbounded expansion): a.h -> b.h -> a.h
  in file included from D:/work/a.cpp:1
```

## VS Code 插件

插件调用与 CLI 相同的展开引擎，适合在编辑器中快速复制或生成提交文件。

### 安装

仓库根目录执行：

```powershell
pwsh -File scripts/package-vsix.ps1
code --install-extension (Get-ChildItem .\dist\algocopy-*.vsix | Select-Object -First 1) --force
```

Windows 也可以直接执行：

```bat
scripts\install-extension.bat
```

macOS/Linux 或安装了 Bash 的环境可以执行：

```bash
bash scripts/install-extension.sh
```

VSIX 内嵌了 `bin/algocopy.exe` 与 `bin/clang-resource/`，安装后执行一次 `Developer: Reload Window` 即可使用。不要把插件目录手工复制到 `%USERPROFILE%\.vscode\extensions\`，VS Code 可能会将其标记为废弃而不加载。

> **Linux/macOS**：Marketplace 上的 VSIX 内嵌的是 **Windows 版** `algocopy.exe`，在 Linux/macOS 上无法运行（会报 `spawn ... EACCES`）。请从 Release 下载 `algocopy-<版本>-linux-x64.vsix`（内置 Linux 原生 CLI），或按 [`docs/LINUX.md`](docs/LINUX.md) 本地构建并在 `algocopy.executablePath` 指定。

### 常用操作

- `Ctrl+Shift+C`（macOS：`Cmd+Shift+C`）：展开当前 C++ 文件并复制到剪贴板；
- `Ctrl+Alt+C`（macOS：`Cmd+Alt+C`）：备用快捷键；
- 命令面板：`AlgoCopy: 展开当前文件并复制`；
- 命令面板或编辑器右键：`AlgoCopy: 展开当前文件并写入同目录 .algocopy.cpp`；
- `AlgoCopy: 显示输出`：打开完整诊断面板。

插件只处理磁盘上的 `.cpp`/`.c` 文件。展开前默认保存当前文件；成功后状态栏显示行数和字符数，失败时不会复制半成品，并会在通知和 `AlgoCopy` 输出面板中保留诊断。

### 设置

常用设置包括 `algocopy.includePaths`、`algocopy.defines`、`algocopy.std`、`algocopy.target`、`algocopy.keepConditions`、`algocopy.verify` 与 `algocopy.executablePath`。可在 `.vscode/settings.json` 中配置：

```json
{
  "algocopy.includePaths": [
    "${workspaceFolder}/include",
    "D:/libs/acl"
  ],
  "algocopy.defines": ["ONLINE_JUDGE"],
  "algocopy.std": "c++20"
}
```

完整的设置项、默认值和取值说明见 [`extensions/vscode/README.md`](extensions/vscode/README.md)。

插件查找 CLI 的顺序是：`algocopy.executablePath` → `ALGOCOPY_EXE` → 插件内嵌的 `bin/algocopy.exe` → 工作区 `build/algocopy.exe` → `PATH`。

## 核心行为

### 默认展开模式

1. 按预处理包含顺序内联用户头文件，标准库/编译器头只保留原始 `#include`；
2. 按标准化绝对路径去重，处理头文件守卫和 `#pragma once`；
3. 从 `main`、有副作用的全局对象和其他语义根出发，沿 Clang AST 引用关系保留需要的声明；
4. 未使用的自由函数、变量、类型、命名空间成员和宏会被裁剪；类成员和模板家族按保守规则处理；
5. 按假定宏集求值条件编译，默认只定义 `ONLINE_JUDGE`；
6. 输出保持源文件中的相对顺序、必要的宏和用户 pragma，并以单个换行结尾。

标准库头不会展开。用户头文件中的 `<format>`、`<string>` 等系统头会随 include 行保留并按解析路径去重。

### `--keep-conditions` 模式

当 OJ 的宏环境无法确定时，可以使用：

```bash
algocopy main.cpp -I include --keep-conditions -o expanded.cpp
```

这个模式保留所有 `#if/#ifdef/#else/#endif`、声明和宏，只按包含顺序拼接文件，不做 AST 裁剪。需要多套宏集时，可以分别运行默认模式：

```bash
algocopy main.cpp -D ONLINE_JUDGE -o oj.cpp
algocopy main.cpp -D LOCAL -D DEBUG -o local.cpp
```

### 错误与输出保证

- 找不到头文件、解析失败、无界循环包含都会终止运行并报告源文件与行号；
- `--verify` 失败时不会写入输出；
- `--verify-isolated` 适合在提交前检查是否残留用户头文件依赖；
- 平台宏（例如 `__linux__`、`_WIN32`、`__cplusplus`）可能触发 warning，因为解析目标与 OJ 平台不一定相同；可以用 `-D/-U` 对齐，或使用 `--keep-conditions`。

更多裁剪规则、声明范围和失败模式见 [`FEATURES.md`](FEATURES.md)。

## 预编译头缓存

AlgoCopy 会把主文件开头连续的系统头 include 前缀在后台构建为 PCH，减少重复解析 `<bits/stdc++.h>` 等大块系统头的时间。PCH 只影响速度，不改变展开结果。

- Windows 默认目录：`%LOCALAPPDATA%\AlgoCopy\pch`；没有 `LOCALAPPDATA` 时使用临时目录；
- 默认保留最近 6 条，每条约 18 MB，可由 `ALGOCOPY_PCH_KEEP` 调整为 1–64；
- 缓存 key 包含 Clang 版本、目标三元组、标准、宏、搜索路径、resource-dir、前缀文本、工作目录和相关环境变量；
- `-I` 引入的用户头即使使用尖括号写法，也不会进入可用 PCH；该次运行会留下 `.fail` 并走无缓存路径，避免把用户声明固化进 AST；
- 设置 `ALGOCOPY_NO_PCH=1` 可以禁用缓存，设置 `ALGOCOPY_PCH_DIR` 可以隔离缓存目录。

## 测试与打包

### 测试

```bash
node tests/run_tests.mjs
node extensions/vscode/test/smoke.cjs
node extensions/vscode/test/activation.cjs
```

纯文本工具单测：

```powershell
.\build\algocopy_text_tests.exe
# 或：ctest --test-dir build
```

回归脚本会分别检查原始多文件程序、展开后的单文件和两者的运行结果；同时覆盖模板、宏、条件编译、循环包含、命名空间裁剪、ADL 运算符、`--verify`、`--watch`、PCH 等场景。

### 打包 CLI 与 VS Code 插件

```powershell
# 先完成构建
scripts\build.bat

# 生成包含 CLI、资源头、VSIX、文档和许可证的 Windows ZIP
pwsh -File scripts/package.ps1

# 只生成 VSIX
pwsh -File scripts/package-vsix.ps1
```

产物默认位于：

- `dist/algocopy-<版本>-win64.zip`；
- `dist/algocopy-<版本>.vsix`。

要发布到 VS Code Marketplace（发布者 `reed`）时，见 [`docs/PUBLISHING.md`](docs/PUBLISHING.md)：其中说明了 `vsce publish`/Trusted Publishing 流程、手工 vsix 必须写 `GalleryFlags=Public`（否则会被当作未公开），以及升版本号重新发布的步骤。

版本号只在仓库根的 `version.txt` 维护一处，CMake、打包脚本和安装脚本都读取它。打包前会执行 `scripts/check-version.ps1`，若 `version.txt` 与 `extensions/vscode/package.json` 的版本不一致则直接报错退出。

修改 CLI 后必须重新打包并覆盖安装 VSIX，否则 VS Code 仍可能运行安装包中旧的 CLI 副本。

## 环境变量

| 变量 | 作用 |
| --- | --- |
| `ALGOCOPY_TARGET` | 覆盖目标三元组自动探测 |
| `ALGOCOPY_EXE` | VS Code 插件使用的 CLI 路径 |
| `ALGOCOPY_VERIFY_CMD` | `--verify` 使用的编译器 |
| `ALGOCOPY_NO_PCH` | 非空时禁用 PCH 缓存 |
| `ALGOCOPY_PCH_DIR` | 覆盖 PCH 缓存目录 |
| `ALGOCOPY_PCH_KEEP` | PCH 缓存保留条数，范围 1–64；非法值按默认 6 处理 |
| `LLVM_ROOT` | 未通过 `-DLLVM_ROOT` 配置时使用的 LLVM 目录 |

## 已知边界

- 引用分析停在语法级，不是完整的重载决议和模板实例化分析；函数指针、虚函数派发或部分模板依赖名间接调用仍可能无法从 AST 引用图中直接看到；
- 模板家族整体保留、类成员整体保留等保守策略用于降低误删风险，但不会替代目标编译器验证；
- 内置 Clang 与目标 GCC 的接受度可能不同，排查时应分别检查原文件能否被 Clang 解析、展开文件能否被目标编译器构建；
- `--keep-conditions` 不做裁剪；`--verify` 因为会传入 `-I`，不能证明输出完全自包含，提交前请使用 `--verify-isolated`；
- 工具支持非 ASCII 路径，但 MinGW 的 `ld` 可能无法在中文路径下创建输出文件，编译产物建议放在纯 ASCII 目录；
- 当前主要在 Windows 11、MSVC 2022 和 LLVM/Clang 23.1.5 上验证，Linux/macOS 构建尚无完整实测记录。

## 项目结构与文档

| 路径 | 内容 |
| --- | --- |
| `src/driver/` | CLI 参数、文件与 stdin/stdout、ClangTool、诊断和 PCH |
| `src/preproc/` | include、宏、条件区间、头文件守卫和包含环记录 |
| `src/graph/`、`src/analysis/` | AST 引用图、可达性和模板家族判定 |
| `src/render/` | 预处理顺序、声明、宏和输出组装 |
| `src/vfs/`、`src/util/` | 文件系统适配、路径和纯文本工具 |
| `extensions/vscode/` | VS Code 命令、设置、CLI 调用和反馈 |
| `tests/` | 回归用例、PCH 专项和纯文本单测 |

进一步阅读：

- [`FEATURES.md`](FEATURES.md)：展开与裁剪规则、输出形态和失败模式；
- [`prompt.md`](prompt.md)：需求、硬约束和验收标准；
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)：模块划分、引用图、渲染和 PCH 细节；
- [`extensions/vscode/README.md`](extensions/vscode/README.md)：插件的完整安装、配置和行为说明。

## 许可证

AlgoCopy 以 MIT 许可证发布。LLVM/Clang、zlib、zstd 等第三方组件的许可证和归属信息见 [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt) 与 [`third_party/licenses/`](third_party/licenses/)。
