# AlgoCopy 的 VS Code 插件

在编辑器里按 `Ctrl+Shift+C`（macOS：`Cmd+Shift+C`），把当前 C++ 文件展开成可提交的单文件并
写入剪贴板；同时状态栏会显示展开结果的行数与字符数。备用键 `Ctrl+Alt+C`（macOS：`Cmd+Alt+C`），
可在命令面板执行 `AlgoCopy: 展开当前文件并复制`，或在编辑器里右键选择 AlgoCopy。

## 安装

插件不依赖任何 npm 包，用 VSIX 安装（**不要**把目录手工拷进 `~/.vscode/extensions/`，那样会被 VS Code 标记为废弃、根本不会加载）：

```bash
# 仓库根目录执行；脚本会打包并调用 code --install-extension
bash scripts/install-extension.sh        # Windows: scripts\install-extension.bat
# 或手工：
pwsh -File scripts/package-vsix.ps1
code --install-extension "dist/algocopy-$(cat version.txt).vsix" --force
```

VSIX 内嵌了 `bin/algocopy.exe` 与 `bin/clang-resource/`，装完重载窗口（`Developer: Reload Window`）即可用，不需要另外配置路径。

改了 CLI 之后要重新跑一次安装脚本（或把 `algocopy.executablePath` 指向新构建的 `build/algocopy.exe`），因为 VSIX 里带的是安装时的副本。

## 需要先做好什么

如果用的是仓库里打包出的 VSIX，可执行文件已经内嵌，装完即可用。开发时也可以自己构建（见仓库根 `README.md`），
插件按以下顺序查找：

1. `algocopy.executablePath` 设置（支持 `${workspaceFolder}` 与环境变量）；
2. `ALGOCOPY_EXE` 环境变量；
3. 插件安装目录的 `bin/algocopy.exe`（VSIX 内嵌）；
4. 各工作区根目录的 `build/algocopy.exe`（`build/algocopy`）；
5. `PATH` 上的 `algocopy`。

都找不到时，通知里会列出实际尝试过的路径，便于排查。

## 设置

| 键 | 默认值 | 说明 |
| --- | --- | --- |
| `algocopy.executablePath` | 空 | 可执行文件路径；留空则自动查找 |
| `algocopy.includePaths` | `[]` | 头文件搜索路径，支持 `${workspaceFolder}`、`${fileDirname}`、`$HOME`、`%USERPROFILE%` |
| `algocopy.defines` | `["ONLINE_JUDGE"]` | 裁剪条件编译时假定的宏集合（`-D`） |
| `algocopy.undefines` | `[]` | 额外取消的宏（`-U`），优先于 `defines` 与编译器预置宏 |
| `algocopy.std` | `c++17` | 解析用的标准：`c++17` / `c++20` / `c++23` / `c++26` |
| `algocopy.target` | 空 | 目标三元组（`--target=`）；留空由 CLI 用 `g++ -dumpmachine` 探测 |
| `algocopy.keepConditions` | `false` | 保留 `#if/#ifdef` 原结构与全部代码（`--keep-conditions`） |
| `algocopy.verify` | `false` | 展开后调用 `g++` 做语法检查，不通过则不复制（`--verify`） |
| `algocopy.showStats` | `true` | 是否在状态栏显示行数/字符数 |
| `algocopy.saveBeforeExpand` | `true` | 展开前自动保存当前文件 |

示例（`.vscode/settings.json`）：

```json
{
  "algocopy.includePaths": ["${workspaceFolder}/include", "D:/libs/acl"],
  "algocopy.defines": ["ONLINE_JUDGE"],
  "algocopy.std": "c++20"
}
```

## 行为

- 只处理磁盘上的 `.cpp`/`.c` 文件；未保存的修改会先保存（可在设置中关闭）。
- 成功：内容进入剪贴板，状态栏显示 `AlgoCopy：已复制到剪贴板（N 行 / M 字符）`。
- 另有命令 `AlgoCopy: 展开当前文件并写入同目录 .algocopy.cpp`（右键菜单/命令面板），把结果写到源文件旁的 `<名字>.algocopy.cpp` 并打开，便于直接提交或对拍。
- 失败：**不会**把半成品写入剪贴板；弹出错误通知（前几行诊断），完整输出在 `AlgoCopy` 输出面板。
  诊断自带文件绝对路径与行号，例如 `D:/work/a.cpp:1:10: error: 'nope.h' file not found`。
- 命令面板里还可直接执行 `AlgoCopy: 展开当前文件并复制` 与 `AlgoCopy: 显示输出`。
- 如果 `Ctrl+Shift+C` 被别的扩展抢占（例如某些测试/覆盖率扩展也绑了这个键），用备用键 `Ctrl+Alt+C`，
  或在 `Ctrl+K Ctrl+S` 里搜索 `AlgoCopy` 重新绑定；插件只会响应 `.cpp`/`.c` 编辑器内的按键。
