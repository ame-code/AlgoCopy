# AlgoCopy 项目交接

AlgoCopy 面向算法竞赛，将依赖本地头文件的多文件 C++ 题解展开为可提交到 OJ 的单文件。当前版本为 0.1.2，包含原生 CLI 和调用同一 CLI 的 VS Code 插件；已发布到 VS Code Marketplace（publisher `reed`）。需求与验收标准见 [prompt.md](prompt.md)，用户用法见 [README.md](README.md)，裁剪规则见 [FEATURES.md](FEATURES.md)。

## 架构与入口

| 路径 | 职责 |
| --- | --- |
| `src/driver/` | 参数、文件和 stdin/stdout、ClangTool 调用、诊断与 PCH 缓存 |
| `src/preproc/` | 用 Clang PPCallbacks 记录 include、宏和条件区间，识别头文件守卫与包含环 |
| `src/graph/`、`src/analysis/` | 收集 Clang AST 引用边，以 `main` 和其他必须保留的声明为起点计算可达性，统一判定模板家族 |
| `src/render/` | 按预处理包含顺序和源文件偏移组装输出，保留依赖的宏与声明。`concat.cpp` 对应 `--keep-conditions` |
| `src/vfs/` | 源文件内容与 Windows UTF-8 路径转换 |
| `src/util/` | 纯文本工具（换行归一、JSON 转义、环境变量展开），不依赖 Clang，可被单元测试单独编译 |
| `extensions/vscode/` | 插件命令、配置、CLI 调用、剪贴板和错误反馈 |
| `tests/cases/`、`tests/run_tests.mjs` | 回归输入、文本断言、诊断检查与 GCC 三阶段验证 |
| `tests/unit/` | `algocopy_text_tests`：纯文本工具的单测（CMake 目标，不链接 LLVM） |

## 当前行为

- CLI 支持 `-I`、`-D`、`-U`、`--std=c++17|c++20|c++23|c++26`（也接受 `gnu++` 写法）、`--target`、文件或 stdin 输入，以及 stdout 或 `-o` 输出。默认显式宏集为 `ONLINE_JUDGE`，支持 `--no-default-defines`。长选项同时接受 `--name=value` 与 `--name value` 两种写法。解析失败会返回非零退出码并报告文件及行号。
- 输出辅助：`-v` 打印文件数与保留/裁掉的声明数，`--stats-json` 往 stderr 打一行 JSON（`file/included/kept/dropped/bytes/files`），`--line-directives` 在每个片段前插 `#line` 让展开结果的报错指回源文件，`--watch` 监听主文件与所有参与展开的头文件并在变化时重新展开（必须配合 `-o`），`--verify`/`--verify-cmd` 用 g++ `-fsyntax-only` 复查输出后再落盘。展开与 `--verify` 共用 `userCompileArgs()`，两边宏集不会漂移。普通 `--verify` 会把 `-I` 一并传给编译器，因此证明不了自包含；`--verify-isolated` 只给 `-std` 与默认 `ONLINE_JUDGE`、不带任何 `-I`，能抓出残留的用户头 include（二者同时给出以隔离模式为准）。
- 用户头文件按包含顺序内联。守卫和 `#pragma once` 防止重复展开，无守卫头按实际预处理行为保留有意义的重复包含，无界包含环报错。系统头通过 `#include` 保留。已由先前 include 提供且有守卫的系统头可去重，`<cassert>` 和 `<assert.h>` 保留重包含语义。
- 默认只输出启用的条件分支，并裁剪未引用的自由函数、可安全移除的变量、类型定义、模板家族及宏。根集合只有 `main`、有副作用的全局对象和 `[[maybe_unused]]`/`constructor`/`destructor` 函数；类、结构、联合、枚举与别名不在其中，没人引用就整段消失。被保留的类保留其成员，命名空间递归裁剪。`--keep-conditions` 保留所有分支与声明，走独立的 include 拼接路径。
- VS Code 提供 `Ctrl+Shift+C`、命令面板和编辑器右键菜单。主要设置是 `algocopy.includePaths`、`algocopy.defines`、`algocopy.undefines`、`algocopy.std` 和 `algocopy.executablePath`。另有命令 `algocopy.expandToFile` 把结果写入源文件同目录的 `<名字>.algocopy.cpp` 并打开。失败时查看 AlgoCopy 输出面板的实际 CLI 参数和完整诊断。
- PCH 加速主文件开头连续的系统 include 前缀，按 Clang 版本、缓存格式版本、target、语言标准、宏、搜索路径、前缀文本、工作目录及 `CPATH`/`CPLUS_INCLUDE_PATH`/`C_INCLUDE_PATH` 复用。默认保留 6 条（`ALGOCOPY_PCH_KEEP` 可调 1–64，非法值按 6 处理）。Windows 缓存默认位于 `%LOCALAPPDATA%/AlgoCopy/pch`。设置 `ALGOCOPY_NO_PCH=1` 可排查缓存相关差异，`ALGOCOPY_PCH_DIR` 可改缓存目录。
- PCH 构建互斥靠 `<key>.lock`：**由构建子进程自己抢锁**（不是父进程）。父进程写完 job 就退出，若让它持锁，锁里记的 PID 在真正构建时已死亡，别的进程会判成陈旧并接管，互斥失效。锁里写 PID 与时间戳，持有者退出或超过 15 分钟即回收；内容读到空时只在文件存在超过 15 秒才回收，避免把「刚创建」误判成陈旧。子进程发布 `.pch` 后才放锁，多个进程同时冷启动只会产生一次构建（`pch-concurrency` 用例守着）。
- **前缀只许收系统头**。`leadingSystemIncludes` 只按文本认尖括号，所以 `-I` 指向用户目录时 `#include <user.hpp>` 也会被收进前缀——那种头一旦进 PCH，声明就固化进 AST，预处理器不再重放文件，渲染器看不到它们，展开结果会静默缺掉函数与宏（字符串 include 因为不是尖括号本来就进不去）。现在 `EnterCollector` 用 `SrcMgr::CharacteristicKind` 记录：除主文件外出现 `C_User` 就整条作废并写 `.fail`。判断 `C_User` 前必须先过 `getFileEntryRefForID`，因为 `<built-in>` 这类内存缓冲区没有 FileEntry 却报 `C_User`，早期漏掉这层会把纯系统头前缀一起否掉。

## 验证与交付快照

- 最近一次完整验证为 2026-12-08：回归 **67/67**（62 用例 + 4 条 PCH 专项 + 1 条 `verify-isolated` 检查），纯文本单测 `algocopy_text_tests` 通过，插件冒烟与激活 e2e（`extensions/vscode/test/activation.cjs`）均通过（本 worktree 内自建 `build/` 构建）。普通正例依次编译原始文件与展开文件，再对同一输入比较 stdout 和退出码。负例检查诊断及失败时的输出行为。除 `tests/cases/` 下的用例外，脚本还跑四条 PCH 专项检查：`pch-retention`（多种系统头前缀能共存，默认 6 条上限）、`pch-concurrency`（8 进程同时冷启动只允许一次构建，按 clang 落盘 PCH 时的 `<key>.tmp*` 计数，并断言无残留 `.lock`/`.job`）、`pch-stale-lock`（把锁换成已退出进程的 PID 后该 key 仍能重建）、`pch-temp-cleanup`（陈旧临时文件会被 `pruneCache` 回收）。后三条在把抢锁改回父进程、禁用陈旧回收、或把临时文件匹配写错形态时都会失败。
- `t43` 覆盖空元组 CTAD、类模板依赖和 `using` 声明。`t44` 覆盖 `std::ranges`、`std::views` 的命名空间别名。`t45` 覆盖「未被使用的库模板特化随适配类型一起被裁」。`t46` 覆盖多声明符与宏生成声明，`t47` 覆盖 concept 与推导指引，`t48` 覆盖 ADL 自由运算符，`t49` 覆盖 `#pragma GCC` 行保留，`t50` 覆盖 C++26，`t51` 覆盖 `--verify`，`t52` 覆盖匿名 `struct`/`union`/`enum` 的 `typedef` 只输出一遍，`t53` 覆盖未被引用的类型定义随引用图裁掉，`t54` 覆盖 `--line-directives` 的 `#line` 行号，`t55` 覆盖 `--stats-json` 的统计输出，`t56` 覆盖 `--watch` 缺少 `-o` 的负例，`t57` 用真子进程验证 `--watch` 能读到改过的头文件（不是缓存字节），`t58` 验证 `--verify` 会转发用户的 `-D`，`t59` 验证 `--watch` 下把有守卫的头改成无守卫后，重复包含判定会跟着更新，`t60` 验证 `--verify` 会转发用户的 `-I`（靠 `--keep-conditions` 留下的 `#if __has_include("dep.hpp")` 把搜索路径变成硬依赖），`t61` 验证 `-U` 会转发给 verify（用编译器自带的 `__GNUC__` 做探针，且刻意不 include 系统头，否则 glibc 的 VARARGS 依赖会让两版都红），`t62` 验证 `-I`/`-D` 写成「选项 + 空格 + 值」的分离式时 harness 仍能正确转发，`t63` 覆盖「`-I` 引入的尖括号用户头不许进 PCH」：该用例连跑两次（第二次吃 PCH），断言两次输出逐字节相同、`g++ -fsyntax-only` 通过、且缓存里只留下 `.fail` 而**没有** `.pch`。用原版二进制跑同一场景可看到 warm 结果丢掉 `userlib_sum` 与两个系统 include，所以这条断言确实能抓住该缺陷。`case.json` 的 `pchReuse` 让 harness 等缓存落地（`.pch` 或 `.fail` 出现）再重跑；`expectUsable:false` 断言前缀被否决。
- 2026-12-02 的修复还让 `--target` 真正生效、`--std` 接受 c++26 与 gnu++ 写法、`-v` 同时报告保留与裁掉的声明数，VS Code 插件补上 `algocopy.target`/`keepConditions`/`verify` 三个设置。改动规则时用最小用例先验证展开前后可编译且行为一致。
- `--watch` 在同一个进程里反复展开，因此 `expandTranslationUnit` 入口会清空两份进程级缓存：`FileStore`（文件字节）与 `clearHeaderGuardCache()`（守卫探测结论）。两者都永不失效，不清空的话头文件改动会被第一轮结果覆盖掉（`t57` 守字节、`t59` 守守卫判定）。
- `dist/algocopy-<版本>.vsix` 与 `dist/algocopy-<版本>-win64.zip` 于 2026-12-09 重新打包，包含本文件记录的全部修复。已用 `code --install-extension .\dist\algocopy-<版本>.vsix --force` 覆盖安装，`bin\clang-resource` 共 322 个文件。改代码后必须重跑两个打包脚本并重装，否则用户仍在跑旧 CLI。归档体积随构建变化，不在文档中写死具体 MB 数。
- 核对打包是否真的带上了新 CLI：**在同一检出内**，`build/algocopy.exe`（打包脚本读取的那份）、`dist/algocopy/algocopy.exe`、`dist/vsix/extension/bin/algocopy.exe` 与 `%USERPROFILE%\.vscode\extensions\algocopy.algocopy-0.1.0\bin\algocopy.exe` 的 SHA256 必须完全相同。别拿别的 worktree 或主检出的 `build/` 来比——每个检出各有一份 exe，彼此不同是正常的，按字面跨检出核对必然误报。这里也刻意**不记具体哈希值**：链接时间戳让同一份代码每次构建的哈希都变，写死一个值下次打包就立刻过期，还会让文档改动白白与人冲突。
- 2026-12-08 的发布前评估记录已归档到 `docs/releases/RELEASE-0.1.0-FIXES.md`；其中列出的 7 项问题均已在后续提交中修复，发布状态以本文件与 `README.md` 为准。

## 构建、测试与打包

- 已验证环境为 Windows 11、MSVC、CMake/Ninja 和 LLVM/Clang 23.1.5。项目源码以 C++20 构建，运行时解析标准由 `--std` 控制。LLVM 链接需要 zlib/zstd 静态库，可用 `pwsh -File scripts/build-deps.ps1` 准备，或通过 CMake 参数指定本机路径。
- **改了头文件却像没改**多半是构建侧问题，不是 AlgoCopy 的缓存没清：`rules.ninja` 里 `msvc_deps_prefix` 若与 `cl.exe` 实际输出的 `注意: 包含文件:` 前缀对不上（中文 locale 下的乱码形式就会这样），ninja 的 `deps = msvc` 一条头文件依赖都记不下来，`ninja -t deps` 全是 `#deps 0`，于是改 `guards.h` 后 `ninja` 报 `no work to do`，测的仍是旧二进制。用 `VSLANG=1033` 或 ASCII locale 可绕开，或删掉 obj 强制重编。CI 是全新配置，不受影响。
- 已配置的构建目录可在 MSVC 开发者环境中运行 `cmake --build build`。`scripts/build.bat` 含本机绝对路径，会先删除 `build/` 再配置，使用前核对路径。运行和分发时将 `clang-resource/` 与 CLI 放在同一目录。
- 运行 `node tests/run_tests.mjs`、`node extensions/vscode/test/smoke.cjs`、`node extensions/vscode/test/activation.cjs`，以及纯文本单测 `./build/algocopy_text_tests.exe`（或 `ctest --test-dir build`）。回归脚本按 `GXX` 或 PATH 上的 `g++` 找编译器，不再写死本机路径。新增回归放在 `tests/cases/`，通过 `case.json` 配置语言版本、编译宏、输入与断言。
- 版本号只维护在仓库根 `version.txt`：CMake、`scripts/package.ps1`、`scripts/package-vsix.ps1` 与两个安装脚本都读它，打包前 `scripts/check-version.ps1` 会校验 `version.txt` 与 `extensions/vscode/package.json` 一致，不一致直接失败。改版本时同时改这两处。
- `pwsh -File scripts/package-vsix.ps1` 生成内嵌 CLI 和资源头的 VSIX，`pwsh -File scripts/package.ps1` 生成 Windows ZIP。用 `code --install-extension .\dist\algocopy-<版本>.vsix --force` 安装，再在 VS Code 重载窗口。
- `.github/workflows/build.yml` 在 `windows-latest` 上做全流程验证：装 MSVC 环境、按需缓存并解包 LLVM 23.1.5 到 `C:/llvm`、跑 `scripts/build-deps.ps1` 编 zlib/zstd、配置并构建、用 MSYS2 UCRT64 的 g++ 跑回归与插件冒烟/激活测试、跑纯文本单测，失败时上传 `tests/out`。另有两个 Linux job：`linux` 用官方 LLVM 23.1.5 Linux 预编译包（`LLVM-23.1.5-Linux-X64.tar.xz`）+ 系统 zlib/zstd 做完整 configure/build 并跑 ctest 与三阶段回归；`linux-unit` 用系统 g++ 快速跑纯文本单测。`third_party/` 下的 `.lib` 仅 Windows 需要，Linux 经 `-DZLIB_LIB/-DZSTD_LIB/-DZSTD_INCLUDE` 用系统库替代。CI 主力仍是 Windows（唯一本地实测平台），Linux job 用于覆盖跨平台构建。

## 发布到 VS Code Marketplace（重要，AI 必读）

发布者固定为 `reed`（Marketplace 上 `algocopy`、`ame-code` 都不是有效 publisher）。`extensions/vscode/package.json` 的 `publisher` 必须是 `reed`。完整细节见 [`docs/PUBLISHING.md`](docs/PUBLISHING.md)。标准流程：

1. 升版本：同时改 `version.txt` 与 `extensions/vscode/package.json` 的 `version`（`scripts/check-version.ps1` 会校验）。**不能复用商店已存在的版本号**（0.1.0/0.1.1/0.1.2 已存在，新版本至少 0.1.3）。
2. 构建 + 打包（Windows）：`scripts\build.bat` → `pwsh -File scripts\package-vsix.ps1`（出 `dist\algocopy-<v>.vsix`，内含 `bin/algocopy.exe` 与 `clang-resource`）→ `pwsh -File scripts\package.ps1`（出 `dist\algocopy-<v>-win64.zip`）。
3. 建 GitHub Release：tag 用 `v<版本>`，**必须同时上传 `algocopy-<v>.vsix` 和 `algocopy-<v>-win64.zip`**。
4. 发布 Release 会自动触发两个工作流（无需手动）：
   - `publish-marketplace`（Trusted Publishing / OIDC）：按平台发布 **`win32-x64`**（从 Release 的 `algocopy-<v>.vsix` 解出 `extension/`，重新打成 win32-x64）+ **`linux-x64`**（CI 从源码构建原生 CLI），不再发通用包；VS Code 客户端按平台自动选择。
   - `package-linux-vsix`：构建 `linux-x64` 并附加 `algocopy-<v>-linux-x64.vsix` 到该 Release。
   也可 `workflow_dispatch` 手动重跑（`publish-marketplace` 填 `version`；`package-linux-vsix` 填 `release_tag`）。

**最容易踩的坑：**

- `publisher` 写成 `algocopy`：商城无此 publisher，发布失败——必须 `reed`。
- 复用已有版本号：发布失败——必须升版本，且 `version.txt` 与 `package.json` 两处一致。
- **手工 vsix 的 `extension.vsixmanifest` 必须包含 `<GalleryFlags>Public</GalleryFlags>`**（`scripts/package-vsix.ps1` 已写入）。`vsce publish --packagePath` 会原样上传，服务器按该字段判定公开状态；缺了即使 vsce 打印 `Published`，扩展仍是“未公开”（匿名 `latest/vspackage` 返回 **403**、`vsce show` 查不到）。不要误以为 GalleryFlags 无效、也不要去找所谓“公开开关”——它就是这个标记。
- Release 缺少 `algocopy-<v>.vsix`：`publish-marketplace` 的 win32-x64 重打包会失败；缺少 zip 则影响 Windows 分发。
- Trusted Publishing 已配好（publisher `reed` 下，workflow `publish-marketplace.yml`，Environment 留空）。Azure DevOps 全局 PAT 已于 2026-12-01 退役，别再依赖 PAT；OIDC 由工作流的 `permissions: id-token: write` 提供。

**发布后验证：** `npx @vscode/vsce@latest show reed.algocopy` 能看到新版本；匿名 `curl -I https://marketplace.visualstudio.com/_apis/public/gallery/publishers/reed/vsextensions/algocopy/latest/vspackage` 返回 **200**；item 页 200；查询 flags 含 `public`。

## 已知边界

- 内置 Clang 和目标 GCC 对某些 C++ 写法的接受情况存在差异。排查时分别检查原文件能否被 Clang 解析，以及展开文件能否用目标编译器构建。关注 ADL、模板依赖、命名空间别名、预处理顺序等容易漏保留的场景。
- 非 ASCII 路径已在 Windows 上验证 AlgoCopy 展开。MinGW 链接器可能无法在中文目录中写入可执行文件，回归将可执行文件集中输出到 ASCII 路径。Linux/macOS 尚无实测记录，类成员裁剪等实验性能力尚未实现。
- 仓库以 MIT 许可发布（`LICENSE`），插件 `repository.url` 指向 `https://github.com/ame-code/AlgoCopy.git`。
- 修改裁剪规则时，用触发问题的最小用例验证展开前后可编译且行为一致。新增或修改的代码注释用中文，API 名称、标识符和命令保持原名。
