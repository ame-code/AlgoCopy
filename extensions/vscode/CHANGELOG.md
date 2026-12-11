# Change Log

## 0.1.2

- 修复在 Marketplace 上仍为“未公开”：手工构建的 vsix 内 `extension.vsixmanifest` 缺少 `<GalleryFlags>Public</GalleryFlags>`，导致 `vsce publish --packagePath` 上传后服务器按未公开处理。补回该标记并重新发布。

## 0.1.1

- 重新发布到 VS Code Marketplace（此前 0.1.0 为 Unpublished 状态）；无功能改动。
- 校准发布元数据：`publisher` 改为 `reed`，补充图标、关键词与仓库链接。

## 0.1.0

- 首个版本。调用 AlgoCopy CLI 把依赖本地头文件的多文件 C++ 题解展开为可提交到 OJ 的单文件。
- 命令：`Ctrl+Shift+C`（macOS：`Cmd+Shift+C`）展开并复制；`AlgoCopy: 展开当前文件并写入同目录 .algocopy.cpp`。
- 设置：`algocopy.includePaths`、`defines`、`undefines`、`std`、`target`、`keepConditions`、`verify`、`executablePath` 等。
