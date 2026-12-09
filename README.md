# AlgoCopy

把使用本地头文件的多文件 C++ 题解，展开成可以直接提交到 OJ 的单文件代码。
核心基于 LLVM/Clang LibTooling（真实的 C++ 前端，而不是正则或纯文本匹配）。

## 组成

| 目录 | 内容 |
| --- | --- |
| `src/` | CLI 与展开引擎（Clang Tooling） |
| `extensions/vscode/` | VS Code 插件（`Ctrl+Shift+C` 展开并复制） |
| `tests/` | 回归用例 + 三阶段验证脚本 |

## 构建（Windows / MSVC）

```
# 1. 准备第三方静态库（一次性，生成 third_party/dist/{zlib,zstd}.lib）
pwsh scripts/build-deps.ps1

# 2. 配置并编译（先进入 vcvs64 环境）
cmake -S . -B build -G Ninja -DLLVM_ROOT=D:/llvm23/clang+llvm-23.1.5-x86_64-pc-windows-msvc
cmake --build build
```

`scripts/build.bat` 是上面两步的封装（会先清空 `build/`）。产物为 `build/algocopy.exe`，
同目录下的 `clang-resource/` 是随包复制的内建头文件目录，必须与可执行文件一起分发。

运行依赖：一个可用的 `g++`（用于 `g++ -dumpmachine` 自动探测目标三元组，默认 MinGW-W64）。
也可用 `--target=` 显式指定，避免依赖 PATH。

## CLI 用法

```
algocopy [options] <main.cpp>
algocopy [options] --stdin

  -I, --include <dir>    头文件搜索路径（可重复；支持 $HOME、${HOME}、%USERPROFILE%）
  -D, --define <name>    裁剪条件编译时假定的宏（默认只加 ONLINE_JUDGE）
  -U, --undef <name>     取消某个假定宏
  --std=<ver>            c++17（默认）/ c++20 / c++23 / c++26，仅影响解析
  --target=<triple>      目标三元组（默认用 g++ -dumpmachine 探测，
                         ALGOCOPY_TARGET 环境变量优先）
  -o, --output <file>    输出文件（默认 stdout）
  --keep-conditions      保留 #if/#ifdef 原结构与全部代码（只做 include 拼接）
  --no-default-defines   不再自动定义 ONLINE_JUDGE
  --verify               展开后调用 g++ 做一次语法检查，失败则不写输出
  --verify-cmd <cmd>     --verify 使用的编译器（默认 g++，
                         或 ALGOCOPY_VERIFY_CMD）
  --verify-isolated      不带任何 -I 再编译一次，验证展开结果自包含（可直接提交 OJ）
  --stats-json           往 stderr 打一行 JSON：参与展开的文件、保留/裁掉的
                         声明数、字节数（给编辑器与 CI 解析用）
  --line-directives      在每个片段前插入 #line，展开后报错仍指回源文件与行号
  --watch                监听主文件与所有参与展开的头文件，变化即重新展开
                         （必须配合 -o）
  --stdin                从标准输入读主文件
  --stdin-name <path>    --stdin 时按该路径解析（相对 #include、诊断里的文件名）
  --version              打印版本
  -v, --verbose          打印统计（展开的用户文件数、保留/裁掉的声明数、字节数）
  -h, --help             帮助
```

失败时以非零退出码结束，stderr 输出带**绝对路径与行号**的诊断：

```
D:/work/a.cpp:1:10: error: 'nope.h' file not found
D:/work/a.h:2:10: error: include cycle detected (unbounded expansion): a.h -> b.h -> a.h
  in file included from D:/work/a.cpp:1
```

如果错误其实产生在标准库头内部（最常见的是模板实例化失败，比如 `emplace_back` 的参数与元素类型不匹配），诊断会先给出一条指向**你自己代码行**的行，并在括号里注明真正的系统头位置，随后附上触发的实例化说明；完整链条仍然保留在 stderr，插件只在通知里显示前两行。示例：

```
E:/work/cpp/A.cpp:28:23: error: no matching function for call to 'construct_at' (in system header alloc_traits.h:716)
E:/work/cpp/A.cpp:28:23: note: in instantiation of function template specialization 'std::vector<std::pair<int, int>>::emplace_back<int>' requested here
```

## 展开规则

**硬约束**

- 标准库/编译器头文件（`isInSystemHeader`）不展开，其 `#include` 行原样保留，包括通过用户头文件间接引入的 `<format>` 等。
- 用户头文件按标准化后的绝对路径去重；`#pragma once` 与头文件守卫在输出中不再出现。
- 带守卫的循环包含合法（去重语义），不报错；无守卫的真环检测后报错并列出环上各文件的绝对路径。
- 解析失败、头文件缺失、循环包含都终止并给出行号，绝不输出半成品。
- 模板按“家族”整体判定：家族里任一成员被引用就整族保留（主模板 + 全部显式特化 + 偏特化），整族都没被引用就整族移除；`std::formatter<T>` 这类在用户代码里特化标准库模板的情况按特化本身保留。

**裁剪（默认开启）**

- 未被引用的自由函数、常量初始化的全局/静态变量被移除；被引用的函数、变量、类、命名空间保留。
- 类成员一律保留；模板家族（主模板 + 特化 + 偏特化）整体保留或整体移除。
- 有副作用的全局对象、`extern "C"`、`[[maybe_unused]]`、`__attribute__((constructor))`、用户定义的 `std::formatter<T>` 等间接使用场景保留。
- 命名空间按成员递归裁剪；`using namespace` 不会导致整个命名空间被整体保留。
- 宏：只保留在最终文本中仍被引用（含被保留宏体引用）的 `#define`，保持原有顺序与续行原文；`#undef` 跟随其定义。
- 条件编译：按假定宏集（默认只有 `ONLINE_JUDGE`，不继承本地 `DEBUG` 等宏）求值，只保留被启用的分支并去掉 `#if/#elif/#else/#endif` 指令本身——函数体内部同样如此（未启用分支里的调试打印不会残留）。
- 平台宏警告：如果某个条件依赖编译器/平台预置的宏（`__linux__`、`_WIN32`、`__cplusplus` 等，既不是你的源码 `#define`，也不是 `-D/-U` 给的），会在 stderr 输出带文件行号的 warning，提示该判断在 OJ 上可能取另一支；此时用 `-D/-U` 对齐宏集，或改用 `--keep-conditions` 完全保留条件结构。
- 头文件内的标准库 `#include`（例如用户头里的 `<format>`、`<string>`）跟随该头一起保留，并按绝对路径去重。

## 预编译头缓存

主文件开头连续的 `#include <...>`（空行与前导注释不算断开，遇到别的语句或 `#define` 就停止）会被当作前缀，在**后台子进程**里预编译成 PCH；下次同配置运行时用 `-include-pch` 加载，省掉重新解析 `<bits/stdc++.h>` 这一大块开销（实测 2.1s → 0.9s，工具自身的图分析与渲染只占 ~45ms）。

- 缓存目录：`%LOCALAPPDATA%\AlgoCopy\pch`（无 `LOCALAPPDATA` 时退到临时目录），文件名是 16 位十六进制 key，默认保留最近 6 条（每条约 18MB，共约 110MB）。留得太少会让不同的语言标准、`-D` 组合和项目前缀互相淘汰，每次切换都退回冷解析。
- key 包含 clang 完整版本、缓存格式版本、目标三元组、`-std`、`-D/-U`、`-I` 顺序、resource-dir、前缀文本本身，以及工作目录与 `CPATH`/`CPLUS_INCLUDE_PATH`/`C_INCLUDE_PATH`，所以 `A.cpp` 建好的 PCH `B.cpp` 可以复用，配置或头文件搜索环境一变就自动重建。
- 前缀只收纳**系统头**。如果你用 `-I` 把某个目录加进搜索路径，又用 `#include <name.h>` 引入其中的头，那个头虽然写法上是尖括号，内容却仍属于"要内联展开"的用户代码。这类前缀会被**整体放弃**（即使它后面还跟着 `<bits/stdc++.h>` 也一样，此时这次运行没有加速），同 key 留下 `.fail` 记录说明原因，照常走无缓存路径。原因是 PCH 会把头里的声明固化进 AST，预处理器不再重放那些文件，展开结果会静默缺掉函数与宏。
- PCH 只是加速层：损坏或版本不匹配会被检测到，删除后按无缓存重跑一次，输出与冷跑**逐字节相同**（回归用例覆盖）。
- 首次运行会多花一点时间在后台编译，本次输出不受影响。
- 用 `ALGOCOPY_PCH_DIR` 可以把缓存指到别处（回归测试借此为每个用例隔离缓存，避免顶掉你自己那份）。

## 测试

```
node tests/run_tests.mjs        # 62 个用例 + 4 条 PCH 专项 + 1 条 --verify-isolated 检查
node extensions/vscode/test/smoke.cjs
node extensions/vscode/test/activation.cjs   # 扩展激活 e2e（vscode 桩 + 真实 CLI）
./build/algocopy_text_tests.exe              # 纯文本工具单测（也可 ctest --test-dir build）
```

三阶段验证对每个用例断言：`①` 原始多文件代码可编译运行；`②` 展开后的单文件在**相同编译选项**下可编译运行；`③` 同一输入产生完全相同的输出。任一阶段失败即判为工具 bug。
用例覆盖：基本展开、模板、`std::formatter` 特化、副作用全局对象、`extern "C"`、`[[maybe_unused]]`、守卫/`#pragma once` 去重、
多路径包含同一头文件、宏依赖顺序、条件编译（含函数体内）、嵌套命名空间、`using namespace`、无守卫循环包含（负例）、
守卫循环包含、`<bits/stdc++.h>` 压力用例、用户头间接引入 `<format>`/`<string>`、空元组 CTAD 与依赖名、
`std::ranges` 命名空间别名、未被使用的库模板特化、多声明符与宏生成声明、concept 与推导指引、ADL 自由运算符、
`#pragma GCC optimize/target`、C++26 包索引、`--verify` 自校验、
未被引用的类型定义随引用图一起被裁、匿名 `struct`/`union`/`enum` 的 `typedef` 只输出一遍、
`--line-directives` 的 `#line` 行号、`--stats-json` 的统计输出、`--watch` 缺少 `-o` 的负例、
`--watch` 真的能读到改过的头文件（子进程实测）、`--verify` 会转发用户的 `-D`、
`--watch` 下把有守卫的头改成无守卫后重复包含判定跟着更新、`--verify` 会转发用户的 `-I`、
`--verify` 会转发用户的 `-U`、`-I`/`-D` 写成「选项 + 空格 + 值」的分离式时同样会被转发。

## 打包

```bat
scripts\build.bat                     :: 先构建
pwsh -File scripts\package.ps1        :: 产出 dist\algocopy-0.1.0-win64.zip
```

压缩包内容：`algocopy.exe`、`clang-resource/`（clang 内置头，缺失会导致 `float.h` 找不到）、`vscode-algocopy-0.1.0.vsix`（插件安装包，内嵌 CLI）、`README.md`、`FEATURES.md`、`docs/`，以及许可证与归属材料 `LICENSE`、`THIRD-PARTY-NOTICES.txt` 和 `third_party/licenses/`（LLVM/Clang、zlib、zstd 的许可证正文）。VSIX 内的 `extension/` 目录下也带有同样的许可证材料。

插件单独打包成 VSIX（内嵌 `algocopy.exe` 与 `clang-resource/`，装完即用）：

```bat
pwsh -File scripts\package-vsix.ps1         :: 产出 dist\algocopy-0.1.0.vsix（约 23MB）
```

改完代码后必须重新打包并覆盖安装，否则插件仍在跑旧包里内嵌的 CLI：

```bat
code --install-extension .\dist\algocopy-0.1.0.vsix --force
```

## 已知边界

- 采用语法级（AST 引用）分析而非完整语义分析：仅通过重载决议选中、或仅靠 ADL 找到的函数可能被误判为未使用。模板家族整体保留、类成员一律保留等保守策略降低了误删概率。
- 条件编译按单一假定宏集求值；需要多套宏时请分别展开或用 `--keep-conditions`。平台宏不匹配的情况会以 warning 提示，但不会自动回退。
- `--keep-conditions` 是纯文本拼接模式：不做裁剪，因此输出会包含所有分支与未使用代码。
- `--verify` 会把 `-I` 一并传给编译器，所以只能证明「能和本地头一起编译」，证明不了自包含；想确认展开结果能独立提交到 OJ，用 `--verify-isolated`（不带任何 `-I`，残留的用户头 include 会直接失败）。
- 标准库 include 行按解析到的绝对路径去重，并且**已经进入过 TU 的头文件**（其包含守卫已定义）不再重复输出：`#include <bits/stdc++.h>` 之后再写 `#include <cstddef>`、`#include <type_traits>`，这些行会消失，内容已经在 bits 里。`<cassert>`/`<assert.h>` 例外（配合 `#undef NDEBUG` 重新包含是有意义的）。
- 不实现 P2（类成员裁剪、把平台/编译器宏纳入裁剪判定）；类成员一律保留。
- 非 ASCII（含中文）路径：工具本身支持——命令行按 UTF-16 取回后再转 UTF-8，文件读写走宽字符路径。但 **MinGW 的 ld 无法在中文路径下创建输出文件**（ld.exe: cannot open output file ...: No such file or directory），所以用 g++ 编译时 -o 目标请放在纯 ASCII 目录；这是工具链限制，与展开无关。
- 仅在 Windows 11 + MSVC 2022 + LLVM 23.1.5 上实测通过。代码里平台相关部分都有分支（`_popen`/`popen` 等），CMake 也为非 MSVC 准备了 `-fno-rtti -fno-exceptions` 分支，但 Linux/macOS 构建尚未验证；`third_party/dist` 下的 zlib/zstd 是 Windows 静态库，其他平台需要用系统库替换（`-DZLIB_LIB=`/`-DZSTD_LIB=`）。

## VS Code 插件安装

```bash
bash scripts/install-extension.sh      # Windows 也可用 scripts\install-extension.bat
```

这两个脚本会生成 VSIX 并调用 `code --install-extension dist\algocopy-0.1.0.vsix --force`，然后重载窗口（`Developer: Reload Window`）即可使用。

> 不要把插件目录手工复制进 `%USERPROFILE%\.vscode\extensions\`：VS Code 会把这种未注册的目录写进 `.obsolete`，扩展宿主不会加载它（表现为命令面板里搜不到 AlgoCopy、快捷键无反应）。必须走 `code --install-extension`。

插件查找可执行文件的顺序：`algocopy.executablePath` 设置 → `ALGOCOPY_EXE` 环境变量 → 安装目录内嵌的 `bin/algocopy.exe` → 工作区 `build/algocopy.exe` → `PATH`。失败时通知里会列出所有尝试过的路径。

## 环境变量

| 变量 | 作用 |
| --- | --- |
| `ALGOCOPY_TARGET` | 覆盖自动探测的目标三元组（默认 `g++ -dumpmachine`，MinGW 结果会规范化为 `*-w64-windows-gnu`） |
| `ALGOCOPY_EXE` | VS Code 插件使用的可执行文件路径（仅次于 `algocopy.executablePath` 设置） |
| `ALGOCOPY_NO_PCH` | 非空则禁用预编译头缓存（排查解析类问题或测量冷启动时用） |
| `ALGOCOPY_PCH_DIR` | 覆盖 PCH 缓存目录（回归测试用它隔离每个用例的缓存） |
| `ALGOCOPY_PCH_KEEP` | PCH 缓存保留条数，默认 6，取值 1–64（非整数或超出范围时按默认 6 处理）；每条约 18MB |
| `LLVM_ROOT` | 构建时未传 `-DLLVM_ROOT` 时的默认 LLVM 目录 |

[![](https://img.shields.io/badge/powered_by-dsh-4D6BFE?style=flat-square&logo=deepseek&logoColor=white)](https://github.com/deepseek-ai/deepseek-harness)
