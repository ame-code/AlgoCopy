# AlgoCopy 架构

```
main.cpp            CLI 参数解析、读输入、写输出
  └─ driver/expand  建立 ClangTool，注入 CompilationDatabase
       ├─ preproc/recorder    PPCallbacks：记录 include、宏、被丢弃的条件区段
       ├─ analysis/graph      遍历 AST 收集引用边
       ├─ analysis/valid      从 main + 语义根做可达性判定
       ├─ render/render       按文件重排放置声明、拼接、宏裁剪
       └─ render/concat       --keep-conditions 的纯文本拼接模式
```

## 编译数据库

不使用 `compile_commands.json`：`FixedCompilationDatabase` 里放 `--driver-mode=g++`、`--target=<triple>`、
`-std=<ver>`、`-fsyntax-only`、`-resource-dir=<exe>/clang-resource`、`-I`、`-D`、`-U`。
目标三元组通过 `g++ -dumpmachine` 探测（可用 `ALGOCOPY_TARGET` 覆盖）；MinGW 报告的 `-w64-mingw32`
会规范化为 `-w64-windows-gnu`，否则 clang 会混用 MSVC 头与 libstdc++。

## 记录阶段（PPCallbacks）

- `InclusionDirective`：记下 `#include` 的行、位置、解析路径、是否系统头、是否展开。系统头只保留原行。
- `MacroDefined` / `MacroUndefined`：记录整行原文（含续行），保留顺序与依赖。
- `If`/`Elif`/`Else`/`Endif`/`Ifdef`/`Ifndef` + `SourceRangeSkipped`：记录**条件指令行**与**被跳过区段**，
  输出时把这些字节区间裁掉，于是未启用分支（包括函数体内部的调试代码）彻底消失，指令本身也不再残留。
- `finalize()`：用 `getIncludeLoc` 把每条 include 与它打开的 FileID 对齐，并检测无守卫环。

## 引用图

`GraphVisitor::TraverseDecl/TraverseStmt` 只在非系统头里建边，边来源：`DeclRefExpr`、`MemberExpr`、
`CallExpr` 的被调函数、`CXXConstructExpr`、类型转换、类型声明、父声明、模板主模板。
模板实例化/特化通过 `familyRoot` 归并到主模板，保证“家族整体保留/移除”。

## 裁剪判定

`ValidSet` 从根集合（`main`、类/枚举定义、有副作用的全局对象、`[[maybe_unused]]`、
`constructor`/`destructor`）出发做 BFS，得到的集合即保留的声明。所有类成员一律保留，`extern "C"` 一律保留。

用户为库模板写的特化（家族根在系统头，例如 `std::formatter<Point>`）是例外：它的家族根永远
不会被用户代码引用，却也不能无条件成根——那样会把特化所适配、但实际没人使用的类型（例如只被
`std::tuple_size` 特化提到的 `reed::tuple`）一并钉在输出里。因此 `ValidSet` 先把它登记进
`pending_`，等闭包算出「它所适配的用户声明」是否存活，再把存活的那些以其家族根接入闭包并迭代
到不动点，结果记入 `specs_`；渲染阶段据此过滤同一家族里没被选中的特化。

## 渲染

1. include 片段按路径去重（只统计用户文件，避免系统头抢先“占用”某个路径）。
2. 收集可见声明 → 每段用 `declText` 取源码（吸收同行分号），条件区段在这里被 `sliceMasked` 裁掉。
3. 命名空间 / `extern "C"` 外壳用合成文本，成员递归；空壳自动消失。
4. 宏：扫描最终文本的标识符集合，只保留被引用的 `#define`，宏体参与固定点迭代；守卫宏与 `#pragma once` 丢弃。
5. 输出按 `(文件, 偏移)` 排序拼接，去尾随空白，补单个换行。

## keep-conditions 模式

`renderConcatTranslationUnit` 完全不看 AST：按 include 记录把每个 `#include` 行换成子文件原文，
跳过 `#pragma once`，保留所有条件指令与所有声明。用于“OJ 宏集不确定”的兜底。

## 条件编译里的平台宏警告

`Recorder::checkName()`（src/preproc/recorder.cpp）在每个 `#if/#ifdef/#elif/#elifdef` 条件上判断宏的来源：

1. 源码里 `#define` 过的（`source_macros_`）或命令行 `-D/-U` 给的（`assumed_`）→ 静默；
2. 编译器内置宏（`__linux__`、`_WIN32`、`__cplusplus`…，`MacroInfo::isBuiltinMacro()` 或保留名 `__*`/`_[A-Z]*`）→ 输出 `condition depends on '<name>' from the compiler's own macro set …`；
3. 完全未知的名字 → 输出 `condition tests '<name>', which this platform does not define …`。

只对用户文件（`FileChanged` 里按 `SrcMgr::C_User` 记录）里的条件报警，每条宏名只报一次、最多 8 条，`--keep-conditions` 模式不报（结构本来就不裁剪）。警告不影响判定结果——判定永远基于当前解析目标平台的真实预处理。
