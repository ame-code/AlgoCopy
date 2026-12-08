# AlgoCopy 功能与行为说明

## 1. 为什么不用「把 `#include` 文本粘进去」

朴素拼接会在四类情况下出错，AlgoCopy 用真实 C++ 前端（Clang LibTooling）逐个解决：

| 情况 | 朴素拼接 | AlgoCopy |
| --- | --- | --- |
| 头文件被多次包含（菱形包含、循环包含） | 重复定义 | 按绝对路径去重，守卫/`#pragma once` 生效 |
| 条件编译依赖本地宏 | 编译不过或语义变化 | 按假定宏集（默认只有 `ONLINE_JUDGE`）求值后只留启用分支 |
| 条件依赖平台宏（`__linux__`、`_WIN32`…） | 与 OJ 取值不一致，留下错分支 | stderr 输出 `warning: condition tests '__linux__' …`，用 `-D/-U` 对齐或 `--keep-conditions` |
| 未使用的函数/变量/宏 | 体积膨胀 | 按 AST 引用裁剪 |
| 标准库头 | 被错误展开 | 保留原 `#include` 行 |

## 2. 展开后的文本长什么样

- 顺序即原展开顺序：用户头文件内容出现在其 `#include` 行位置（去重后仅首次），系统头保持原行。
- `#pragma once` 与头文件守卫宏被移除；其余被引用的 `#define` 按原文（含续行、注释）保留。
- 被裁剪的声明整段消失；保留的声明保持原文排版与注释。
- 命名空间与 `extern "C"` 外壳在成员被全部裁剪时会一并去掉，不再留下空块。
- 输出以单个换行结尾，行尾统一为 `\n`。

## 3. 裁剪的判定依据

从 `main`（以及若干语义根）出发，沿 AST 引用边做可达性分析：

- 边来源：`DeclRefExpr`、`MemberExpr`、`CallExpr` 的被调函数、`CXXConstructExpr`、类型转换、类型声明引用、父声明与模板主模板。
- 语义根：`main`、有副作用的全局对象（非 constexpr 初始化或延迟初始化）、`[[maybe_unused]]` 与 `constructor`/`destructor` 属性函数。
- 类型定义不是语义根：类、结构体、联合、枚举、`typedef`/`using` 别名只在被引用时保留，没人引用就整段裁掉，连同它的成员。这避免了「头文件里每个类型都被钉在输出里」；只留下被真正用到的部分。
- 模板家族不是无条件语义根：家族整体按引用判定（任一成员被引用 → 全族保留；无引用 → 全族移除）；被保留成员会连带保留其外层类，避免 `Box<char>::value()` 存活而 `Box` 被删。
- 用户为库模板写的特化（家族根在系统头，如 `std::formatter<Point>`、`std::tuple_size<reed::tuple<Ts...>>`）不自动成根：只有当它适配的用户类型/模板已被其它引用保留时才输出，否则随之裁掉。特化与它适配的类型互相牵连，无条件保留会把没人使用的类型（如只被适配器提到的 `reed::tuple`）钉在输出里。
- 概念（`concept`）按引用保留：模板参数的约束（`template <Addable T>`）、头部约束（`template <class T> requires Addable<T>`）、`static_assert` 断言里的引用，以及函数体/`requires` 表达式里的 `ConceptReference` 都算引用。
- 类模板推导指引（deduction guide）随其推导目标的模板家族一起判定：家族被保留则指引保留，否则一并裁掉。指引决定 `Box b("abcd")` 推导出 `Box<std::string>` 还是 `Box<const char*>`，漏掉会造成静默语义漂移。
- 自由运算符（非成员、`operator<`/`operator==` 等）与形参类型绑定：只要形参涉及的类被保留，该运算符就保留。这是为 `std::sort`（`std::less<void>`）、`std::map`（`std::less`）、`std::find`（`std::equal_to<void>`）这类在系统头模板体内经 ADL 查找用户运算符的场景兜底——显式调用图里看不到这种引用。
- 保守保留：所有类成员、`extern "C"` 块内符号、用户定义的 `std::formatter<T>` 特化（当用到 `std::format`/`print`/`println` 时）。

### 声明的文本范围

- 一条声明语句里有多个声明符（`struct Edge { int to, next; } e[MAXN];`、`int head[MAXN], ecnt;`）时整句保留，不会在第一个逗号处截断。
- 由宏展开产生的声明（`DECLARE_TABLE(a, b)`、`DEF_ARRAY(...)`）按宏调用原样输出，不替换成展开后的名字，也不留下重复分号。
- `#pragma GCC optimize(...)`、`#pragma GCC target(...)` 等用户写的 pragma 行按源位置保留；`#pragma once` 作为包含守卫被移除。

## 4. 条件编译

默认按「OJ 上只有 `ONLINE_JUDGE`」的假设求值：

```cpp
#ifdef LOCAL
void dump() { /* 不会被保留 */ }
#endif
```

指令本身也会被移除，包括函数体内部的：

```cpp
int main() {
#ifdef LOCAL
  dump_state();   // 这一整块连同 #ifdef/#endif 一起消失
#endif
  solve();
}
```

需要保留所有分支时加 `--keep-conditions`（此时只做 include 拼接，不做裁剪）。多套宏集可多次运行：

```bash
algocopy main.cpp -DONLINE_JUDGE -o oj.cpp
algocopy main.cpp -DLOCAL -DDEBUG -o local.cpp
```

## 5. 失败模式（都不产生输出文件）

| 退出码 | 含义 | 例子 |
| --- | --- | --- |
| 2 | 命令行参数错误 | `invalid --std value: c++11 (expected c++17, c++20, c++23 or c++26)` |
| 1 | 解析/包含失败 | `a.cpp:1:10: error: 'nope.h' file not found`；`a.h:2:10: error: include cycle detected (unbounded expansion): a.h -> b.h -> a.h` |
| 1 | `--verify` 未通过 | `algocopy: verify: expanded.cpp:12:3: error: ...`（展开结果没写盘） |

## 6. 输出辅助

| 开关 | 作用 |
| --- | --- |
| `-v` / `--verbose` | stderr 打印一行：参与展开的文件数、保留与裁掉的声明数、输出字节数 |
| `--stats-json` | stderr 打印一行 JSON：`{"file","included","kept","dropped","bytes","files"}`，给编辑器与 CI 解析，不污染 stdout |
| `--line-directives` | 每个片段前插入 `#line <行> "<路径>"`，展开结果编译报错时仍指回源文件行号 |
| `--watch` | 轮询主文件与所有参与展开的头文件（200ms），mtime 变化就重新展开并重写 `-o` 目标；必须配合 `-o` |
| `--verify` / `--verify-cmd` | 展开后用 g++ `-fsyntax-only` 复查一遍，不通过则不写输出；用的是**和展开完全相同**的 `-std/-I/-D/-U` |
| `--verify-isolated` | 与 `--verify` 类似，但只给 `-std` 与默认 `ONLINE_JUDGE`、**不带任何 `-I`**，用于确认展开结果自包含（残留的用户头 include 会像在 OJ 上一样直接编译失败） |

统计里的 `kept`/`dropped` 只统计顶层（翻译单元、命名空间、`extern "C"` 直属）的用户声明，不统计类成员。

`--verify` 与展开共用同一份编译参数（`userCompileArgs()`）。这点不是可选的：只要两边宏集不一致，条件编译就会按两套代码求值——`--verify` 可能撞上根本没启用的 `#error` 分支而误报，也可能因为跳过真正要编译的那一支而漏检。

代价是：既然 verify 拿得到 `-I`，它就**证明不了展开结果自包含**。如果输出里残留了 `#include "用户头"`，verify 照样通过，而提交到 OJ 才会失败。这个取舍是必要的（`--keep-conditions` 保留下来的非活动分支确实需要那些头）。想确认「真的能独立编译」时用 `--verify-isolated`：它只给 `-std` 和默认 `ONLINE_JUDGE`、不带任何 `-I`，残留的用户头 include 会像在 OJ 上一样直接编译失败。

## 7. 已知边界

- 语法级分析而非完整语义：仅通过重载决议才可见的函数仍可能被误判未使用（已用保守策略降低概率）；
  自由运算符按「参数中出现用户类型」建边，因此 `std::sort`/`std::map`/`std::find` 对自定义类型的 ADL 查找已覆盖，
  但通过函数指针、虚函数派发或模板依赖名间接调用的函数不在覆盖范围内。
- `--keep-conditions` 不裁剪任何代码。
- 平台宏警告只提示、不自动改判：判定仍按解析时的目标平台执行。
- 重复出现的同一个标准库头（如主文件与用户头都写 `#include <vector>`）只保留一行；`<cassert>` 例外。
- 默认输出不含 `#line` 指令，展开后的行号与原始文件不同（对 OJ 提交无影响）；调试展开结果时加 `--line-directives`，代价是 OJ 上编译产生的位置信息会指回本地路径。
- `-v` 与 `--stats-json` 的声明计数只统计顶层（翻译单元 / 命名空间 / `extern "C"` 直属）的用户声明，不统计类成员；
  类型定义现在也参与判定，未被引用的类会出现在 dropped 里。
