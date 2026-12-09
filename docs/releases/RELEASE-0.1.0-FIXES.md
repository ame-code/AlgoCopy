# 0.1.0 发布前修复交接（历史归档）

> **状态：历史记录，问题已解决。** 本文件记录 2026-12-08 对 0.1.0 的发布前评估，文中的「暂缓发布」是当时的结论。下列 7 项问题随后均已在源码中修复：返回类型依赖见 `src/graph/graph.cpp`，CRLF 续行见 `src/preproc/recorder.cpp`，`--keep-conditions` 重复包含见 `src/render/concat.cpp`，插件路径与 UTF-8 解码见 `extensions/vscode/lib/expand.js`，打包许可材料见 `scripts/package*.ps1`。当前发布状态以仓库根 `AGENTS.md` 与 `README.md` 为准。

评估日期：2026-12-08。当前结论：**暂缓发布 0.1.0，先完成下列修复与交付验收。**

本文件供其他会话接手，记录已验证的问题、最小复现和验收条件。本次只做评估与复现，没有修改产品源码，没有重新打包或发布。

## 版本与验证范围

- 本地检出：`2ce5378b598c83f7367fb69487f05f075973d8c9`，分支 `main`。
- 评估时远端 `main` 为 `90106d02363cbcab5866ede0ace647cfe2ea8a9d`，比本地领先 8 个提交，包含 Linux CI、插件真实激活测试、`expandToFile` 等改动。**接手时先确认实际修复基线，重新检查问题是否仍存在，不能直接把本地版本结论当作远端最新版本的运行结果。**
- 本地当前源码在独立目录 `build-release-review/` 成功构建；对该二进制运行现有回归逻辑，结果 **66/66 通过**。验证使用的临时入口为 `tests/out/release-review-runner.mjs`，只替换了仓库根、输出目录与二进制路径，未修改测试逻辑。
- 使用新构建 CLI 的插件冒烟通过，输出为 `extension smoke test passed (17 lines, 228 chars)`。
- 下列第 1–3 项均用新构建 CLI 实测：原文件 GCC 语法检查退出码 0，AlgoCopy 展开退出码 0，展开文件 GCC 语法检查退出码 1。复现时设置 `ALGOCOPY_NO_PCH=1`，因此不是 PCH 命中造成的假象。
- 原 `build/algocopy.exe` 与现有分发包都比当前源码旧。旧二进制回归出现失败后已停止，其结果不计入当前源码验收。
- 本地 HEAD 对应的 CI 构建、回归、插件冒烟通过；这与额外发现的最小复现并不矛盾，说明现有回归缺少这些场景。

## 必须完成的修复

### 1. 函数返回类型依赖漏记，导致类型别名被误裁

**优先级：P1；违反项目“原始代码可编译则展开结果必须可编译”的 P0 验收约束。**

位置：[src/graph/graph.cpp](../../src/graph/graph.cpp)，评估版本第 147–153 行，`GraphVisitor::traverseDeclaredType()` 的 `FunctionDecl` 分支。

最小输入 `returntype.cpp`：

```cpp
using Integer = int;
Integer value() { return 7; }
int main() { return value() != 7; }
```

复现命令，`$exe` 指向刚从待修复提交构建的 CLI：

```powershell
g++ -std=c++17 -fsyntax-only returntype.cpp
& $exe returntype.cpp -o returntype.expanded.cpp
g++ -std=c++17 -fsyntax-only returntype.expanded.cpp
```

实际输出丢掉 `using Integer = int;`，只剩两个函数。GCC 报 `'Integer' does not name a type`。

代码证据：该分支遍历函数参数的类型后直接返回，没有处理返回类型对应的依赖。

修复方向：在引用图中补齐函数返回类型依赖，保持正确的声明归属与可达性；不要通过无条件保留所有类型定义绕过缺陷。

验收条件：

- 将最小输入加入正式回归，展开保留 `Integer`，原始与展开结果均编译、运行通过。
- 覆盖普通返回类型与尾置返回类型，并确认未使用的无关类型仍能被裁剪。

### 2. Windows CRLF 多行宏被截断

**优先级：P1；违反 P0 可编译性约束，影响 Windows 常见源文件格式。**

位置：[src/preproc/recorder.cpp](../../src/preproc/recorder.cpp)，评估版本第 81–106 行，`Recorder::lineText()`，尤其第 94 行。

输入必须是实际 CRLF 字节，不能只在编辑器里显示成多行。可在临时复现目录用 PowerShell 7 生成：

```powershell
$source = '#define VALUE \' + "`r`n" + ' 7' + "`r`n" + 'int main() { return VALUE != 7; }' + "`r`n"
[System.IO.File]::WriteAllText((Join-Path $PWD 'crlf.cpp'), $source, [System.Text.UTF8Encoding]::new($false))
g++ -std=c++17 -fsyntax-only crlf.cpp
& $exe crlf.cpp -o crlf.expanded.cpp
g++ -std=c++17 -fsyntax-only crlf.expanded.cpp
```

实际输出：

```cpp
#define VALUE \

int main() { return VALUE != 7; }
```

宏体中的 `7` 丢失，GCC 报 `expected primary-expression before '!=' token`。

代码证据：续行判断只检查 LF 紧前的字节是否为反斜杠；CRLF 中该字节是 CR。

修复方向：正确识别 CRLF 和 LF 的续行边界，在提取指令时保留完整逻辑行。

验收条件：

- 正式回归必须以可检查的实际 CRLF 字节生成输入，避免 Git/编辑器换行转换让用例失效。
- LF 与 CRLF 两种输入均保留完整多行宏，展开后编译、运行结果一致。
- 覆盖多段续行，确认读取不会误吞后续非续行代码。

### 3. `--keep-conditions` 重复包含 `#pragma once` 头，留下本地 include

**优先级：P1；违反 P0 可编译性与单文件交付约束。**

位置：[src/render/concat.cpp](../../src/render/concat.cpp)，评估版本第 87–94 行；首次内联后移除 `#pragma once` 的逻辑在第 113–128 行。

输入 `dep.hpp`：

```cpp
#pragma once
inline int value() { return 7; }
```

输入 `repeat.cpp`：

```cpp
#include "dep.hpp"
#include "dep.hpp"
int main() { return value() != 7; }
```

复现：

```powershell
g++ -std=c++17 -fsyntax-only repeat.cpp
& $exe repeat.cpp --keep-conditions -o repeat.expanded.cpp
g++ -std=c++17 -fsyntax-only repeat.expanded.cpp
```

实际展开结果：

```cpp
inline int value() { return 7; }
#include "dep.hpp"
int main() { return value() != 7; }
```

在原目录编译时发生 `redefinition of 'int value()'`；提交到没有该本地头的 OJ 时则缺少头文件。

代码证据：已被预处理器跳过的重复 include 会出现 `child_fid == 0`，当前逻辑先把原 include 行原样输出，绕过后面的已展开判断。第一次内联又移除了 `#pragma once`，因此第二次引入原头会产生重定义。

修复方向：区分系统 include、已处理的受保护用户头、需要保留的 include，正确处理预处理器跳过的记录。

验收条件：

- 上述输入展开为自包含单文件，不再残留 `#include "dep.hpp"`。
- 输出复制到没有用户头的隔离目录后仍能编译、运行。
- 增加菱形包含回归；保留已有无守卫头有意义的重复包含语义。

补充观察：非激活条件分支内的本地 include 也曾观察到残留，但未作为独立问题完成所有验证。修复本项时应检查 `--keep-conditions` 宣称保留所有分支时能否满足自包含要求，并为确认的问题补最小用例。

### 4. 插件 includePaths 中的环境变量被错误添加工作区前缀

**优先级：P2；建议作为本次发布修复的一部分完成。**

位置：

- [extensions/vscode/lib/expand.js](../../extensions/vscode/lib/expand.js)，评估版本第 13–19 行，`resolveIncludePaths()`。
- [extensions/vscode/extension.js](../../extensions/vscode/extension.js)，第 75 行的实际调用。
- [extensions/vscode/test/smoke.cjs](../../extensions/vscode/test/smoke.cjs)，第 86–90 行目前绕过路径解析器，直接把环境变量传给 CLI，因此没抓到缺陷。

例如环境变量 `ALGOCOPY_AUDIT_INC=C:\headers`，工作区 `C:\workspace`，配置 includePaths 为 `["${ALGOCOPY_AUDIT_INC}"]`。

当前 `resolveIncludePaths()` 先保留未知占位符，再执行 `path.resolve()`，得到 `C:\workspace\${ALGOCOPY_AUDIT_INC}`。CLI 随后展开环境变量，路径已被错误拼接，查找头文件失败。

实测：直接把原始环境变量 include 路径交给 CLI 时退出码 0；经过插件路径解析后退出码 1，报 `dep.hpp file not found`。

修复方向：在判断绝对/相对路径和添加工作区前缀之前，正确处理已承诺的环境变量语法，同时保留 `${workspaceFolder}`、`${fileDirname}` 的行为。

验收条件：

- 测试必须覆盖 `resolveIncludePaths()` 到 `runExpand()` 的实际调用链，不能仅直接调用 CLI。
- 检查已声明支持的 `$NAME`、`${NAME}`、`%NAME%` 形式，以及普通相对路径、绝对路径和 VS Code 占位符。
- 使用带空格的绝对环境变量目录，确认参数仍作为独立参数传递。

### 5. 插件逐块解码 Buffer，可能损坏 UTF-8 中文输出

**优先级：P2；建议作为本次发布修复的一部分完成。**

位置：[extensions/vscode/lib/expand.js](../../extensions/vscode/lib/expand.js)，评估版本第 111–112 行，stdout/stderr 的 `data` 监听。

代码证据：`stdout += chunk` / `stderr += chunk` 会分别把每个 Buffer 转成字符串；多字节字符跨数据块时，每块单独解码会产生替换字符。

已验证的子进程探针内容：

```javascript
process.stdout.write(Buffer.from([0xe4]));
setTimeout(() => process.stdout.write(Buffer.from([0xb8, 0xad, 0x0a])), 100);
```

通过实际 `runExpand(probeFile, { executable: process.execPath, cwd: probeDir })` 调用该探针，子进程退出码 0，但 `stdout` 实得 `���\n`，预期是 `中\n`。

修复方向：对 stdout 和 stderr 都使用流式 UTF-8 解码，例如流的 `setEncoding('utf8')` 或 `StringDecoder`。

验收条件：

- 加入确定性拆分 UTF-8 字节的测试，stdout 和 stderr 都必须还原完整中文。
- 保持现有错误退出码、超时、spawn 失败等行为。

### 6. 分发包缺少项目许可证与依赖许可材料

**优先级：P1；公开分发前完成。**

位置：

- [scripts/package-vsix.ps1](../../scripts/package-vsix.ps1)，评估版本第 15–18 行。
- [scripts/package.ps1](../../scripts/package.ps1)，第 24–26 行。
- [LICENSE](../../LICENSE)，第 12–13 行要求版权与许可声明随副本提供。
- [CMakeLists.txt](../../CMakeLists.txt)，第 100 行起列出链接依赖。

已检查两个真实归档 `dist/algocopy-0.1.0.vsix` 和 `dist/algocopy-0.1.0-win64.zip`：条目名按 `LICENSE|NOTICE|COPYING` 筛选均为空。插件 manifest 中的 `license: MIT` 不能替代许可证正文。

包中还含 Clang resource headers，示例头声明 `Apache-2.0 WITH LLVM-exception`；CLI 链接 LLVM/Clang、zlib、zstd。评估没有完成各依赖版本的完整许可条款核对，接手时应按实际分发组件与版本补齐必要材料。

修复方向：两个打包脚本都带上项目 MIT 许可证；收集实际依赖所要求的版权声明、许可证正文与 NOTICE，并放在用户可以找到的位置。

验收条件：

- 检查最终归档内容，不仅检查 staging 目录。
- ZIP 与 VSIX 都包含项目许可证，以及实际内嵌组件所需的许可/归属材料。
- 确认这些文件来自对应依赖版本，不以手写摘要替代正文。

### 7. 重建并重新打包，保证发布包来自最终验证提交

**优先级：P1；发布交付阻塞项，不是单纯源码修改。**

评估时：

- `build/algocopy.exe` 修改于 2026-12-03，SHA256 前缀为 `5c3febb4`。
- `dist/algocopy/algocopy.exe` 与 `dist/vsix/extension/bin/algocopy.exe` 彼此相同，但 SHA256 前缀为 `030cfa2d`，与上述 build 不同。
- 现有两个归档同样来自 2026-12-03，早于当前 HEAD 的后续修复。

这些哈希仅是本次过期证据，不是将来发布的预期哈希；重新链接会改变哈希。

修复/交付步骤：

1. 确定包含全部修复的最终提交，确认工作区没有混入其他会话的未提交修改。
2. 用该检出的当前源码重新构建，并运行回归、插件冒烟；若采用远端更新后的基线，也执行其单元测试和插件激活测试。
3. 运行两个打包脚本，生成全新的 ZIP 和 VSIX。
4. 检查 build、两个 staging、两个最终归档内的 CLI 是否逐字节相同，resource headers 和许可材料是否完整。
5. 对解压后的 ZIP CLI、VSIX 内嵌 CLI 执行最小冒烟，并在隔离输出目录编译展开结果。
6. 若验证已安装插件，比较同一检出构建的 CLI 与安装目录 CLI 哈希；安装/覆盖现有插件前遵守接手会话获得的授权。

验收条件：最终包的 CLI 来自已验证的最终提交；归档内文件实际正确，而不是只修改文档或只检查 `--version`。

## 构建与测试接手注意事项

- 使用 PowerShell 7。新增或修改的代码注释使用中文。
- 评估时原 `build/CMakeCache.txt` 指向迁移前的 `D:/mingw64/...` 和 `D:/llvm23/...`，直接 `cmake --build build` 会失败；不要因此复用旧 exe 进行验收。
- 已找到的本机依赖路径如下，接手时重新确认是否存在：
  - LLVM：`D:/dev/dev-env/llvm23/clang+llvm-23.1.5-x86_64-pc-windows-msvc`
  - Ninja：`D:/dev/dev-env/mingw64/cur/bin/ninja.exe`
  - zlib：`D:/dev/dev-env/llvm23/dl/zlibsrc/zlib-1.3.1/zlib.lib`
  - zstd：`D:/dev/dev-env/llvm23/dl/zstd-1.5.7/out/zstd.lib`
  - MSVC 环境入口：`D:/Microsoft Visual Studio/18/Community/VC/Auxiliary/Build/vcvars64.bat`
- 可以修复本地构建配置或使用独立构建目录，保留其他会话已有工作。
- 评估版本的正式回归脚本与打包脚本默认读取 `build/algocopy.exe`。使用独立目录时，必须明确各检查实际使用的 exe，避免“新源码、旧二进制”的假通过。
- 既有正式验证入口：

```powershell
node tests/run_tests.mjs
node extensions/vscode/test/smoke.cjs
```

- 评估生成的额外文件位于被忽略的 `build-release-review/` 和 `tests/out/`；最小 C++ 复现还保留在 `C:/Users/14578/AppData/Local/Temp/algocopy-core-audit-20261208/`。临时文件可能被系统清理，以上正文足以重建复现，不应将临时路径作为唯一证据。

## 非阻塞后续改进

以下不作为当前已验证发布阻塞，不必扩展为本轮必做功能：

- `scripts/package-vsix.ps1` 的 `-Version` 会修改 VSIX manifest，但直接复制固定版本的插件 package.json；默认 0.1.0 当前一致，后续传入新版本时应避免两份版本号不同步。
- 插件当前取第一个 workspace folder，并读取未按当前文档限定作用域的配置。多根工作区可能取错路径或设置；该风险尚未完成独立的真实扩展宿主复现。

## 发布复核清单

- [ ] 确认修复基线与远端版本，逐项复核本文件描述是否仍适用。
- [ ] 修复第 1–3 项，加入有效回归，原始与展开代码均编译、运行通过。
- [ ] 修复第 4–5 项，插件实际路径解析链与 UTF-8 分块测试通过。
- [ ] 完成第 6 项，最终 ZIP/VSIX 内许可证与归属材料齐全。
- [ ] 完成第 7 项，最终包与当前已验证构建一致，并通过分发物冒烟。
- [ ] 最终提交的全部适用测试通过，记录验证使用的提交和二进制来源。

完成这些修复后，可以重新评估发布 0.1.0；无需为发布额外增加新功能。
